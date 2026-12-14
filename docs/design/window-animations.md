# Window animations and the drag present cost (fx-deskmotion)

Lane: fx-deskmotion under `docs/directives/fx-deskaccel.md` (owner 2026-11-18,
"movements must be fluid"), plus the owner's request for window animations in the
style of early Mac OS X (10.0-10.2) or similar that fits
`docs/design/ciukios-design-language.md`. Written 2026-11-19. Report:
`build/codex/deskmotion-report.md` in the lane worktree.

## 1. Why a drag's present cost so much on the T23 (upd12e)

Evidence: private log `legacy/local/physical/da2b6d17/drag-2056.log` (read in place).
The two long drags:

| record | frames | fps | present_us | spin_us | saved_kib (engine copy) | scene_px | requests |
| --- | --- | --- | --- | --- | --- | --- | --- |
| line 202 | 84 | 41 | 1,321,000 | 228,000 | 72,698 at 12.45 ns/px | 4,848,187 | 923 |
| line 212 | 71 | 33 | 1,420,000 | 326,000 | 88,850 at 12.89 ns/px | 4,763,544 | 763 |

Present less the engine copy (saved_kib/4 pixels at that record's `rate_ns_kpx`),
the beam spin, the retrace wait and 25 µs per request (round 6's calibration) leaves
795 ms and 776 ms. That is **41.0 and 40.7 ns per composed byte** (scene_px × 4).
In both drags the residue is the kernel replaying the frame's WRITE records on the
CPU. The Savage has no native WRITE (round 5: FILL, COPY and MONO only), so
`swdib_execute` replays WRITE through its generic per-pixel loop: 64-bit
arithmetic, a clip scan and a layout decode per pixel, and a pause call every
8 pixels. The spin is a consequence: frames of 25-30 ms lose the phase lock, so
copies land on the beam.

EXA's own answer for an upload the driver does not accelerate is a plain row
copy. xorg-server 1.7.7 `exa/exa_migration_classic.c` exaMemcpyBox (lines 48-63)
does one memcpy per row of each box. xf86-video-savage 2.3.9
`src/savage_exa.c` registers UploadToScreen (176-179) only as a host-data BCI
blit (AGP MIT needs DRI and a full-pitch box), which is also CPU writes, and
has no Composite (174: "Composite not implemented yet").

Fix (`src/kernel/drivers/video/swdib.c` `rows_execute`): WRITE and FILL go
through the CPU present's row writers. These are `rep movsl`/`rep stosl` into
the write-combined frame buffer, with the 565 packer at 16 bpp. Each record is
cut once to device ∩ source ∩ each clip. Both opcodes store a value that
depends only on the pixel position, so the result is byte-identical to the
per-pixel loop. The host check covers 6,000 random records, four layouts,
clips and unaligned rows (`tests/host/swdib_rows_test.c`). Host timing for an
800×80 WRITE: 8.53 → 1.14 ns/px (7.5×). On the T23 the row present measures
6.33 ns/byte (`[display] present … us=6078 bytes=960000`).

The interact record gains the present stage split, so the next T23 log separates
the causes: `move_us` (move copy with its beam wait), `expose_us`, `damage_us`,
`flush_us`, `replay_kib` (CPU-replayed WRITE payload) and `input_lag_avg_us`.

T23 model (`deskaccel_test.c` t23 profile, the per-pixel loop at the calibrated
40 ns/byte against the rows at 6.33). `DESKACCEL_SPEED` is the pointer's travel
per 10 ms report (×1 = 1,000 px/s). The hardware drags moved 2-3× that: speed 3
reproduces line 212's 33-35 fps and ~70k composed pixels a frame.

| drag | speed | fps before → after | frame ms | present ms | spin ms | input→frame avg/max ms |
| --- | --- | --- | --- | --- | --- | --- |
| About 546×420 | 1 | 60.0 → 60.0 | 7.32 → 5.10 | 6.32 → 4.09 | 0 → 0 | 19.3/26.0 → 16.8/24.1 |
| photo 800×600 | 1 | 57.7 → 58.7 | 13.64 → 10.14 | 12.19 → 8.69 | 0.55 → 0.31 | 26.3/56.8 → 22.1/38.9 |
| photo 1000×640 | 1 | 57.0 → 55.7 | 15.55 → 13.07 | 14.13 → 11.64 | 0.67 → 1.12 | 28.0/48.8 → 26.1/61.3 |
| About 546×420 | 3 | 59.3 → 59.3 | 10.32 → 6.78 | 8.41 → 4.87 | 0.11 → 0.11 | 22.3/55.2 → 18.7/38.8 |
| photo 800×600 | 3 | **35.3 → 49.3** | 27.79 → 15.42 | 24.40 → 12.59 | 7.26 → 2.90 | 50.8/72.8 → 31.0/63.4 |
| photo 1000×640 | 3 | 52.7 → 50.3 | 16.41 → 14.73 | 14.98 → 13.27 | 2.04 → 2.78 | 30.6/60.5 → 29.4/47.4 |

No torn frames in any run. A fast drag of a big window is still below 60 fps.
What remains is the engine copy itself, about 13 ns/px at 32 bpp: 6-9 ms for
800×600 to 1000×640, about the Savage IX's 64-bit SDR copy bandwidth. On top of
that come the beam constraint and the composition of the exposure
(43 ns/px measured). Section 6 lists the remaining options.

## 2. Sources for the animations (researched 2026-11-19)

- Windows: SystemParametersInfo, MSDN archive 2003-12
  (http://web.archive.org/web/20031210052812/http://msdn.microsoft.com:80/library/en-us/sysinfo/base/systemparametersinfo.asp).
  SPI_GET/SETANIMATION predates 98/2000. SPI_GETMENUANIMATION and
  SPI_GETCOMBOBOXANIMATION are "Windows 98 and 2000". SPI_GETMENUFADE,
  SPI_GETTOOLTIPANIMATION/FADE and SPI_GETSELECTIONFADE are "not supported" on
  98/Me. **Windows 98 had roll/slide only; fades came with 2000** and use
  layered (alpha) windows.
- ANIMATIONINFO (https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo):
  "If this member is nonzero, minimize and restore animation is enabled".
- KB187222 (Windows 98), archive mirror
  https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/187/222.HTM:
  "the Animate Windows, Menus And Lists check box … on the Effects tab in the
  Display Properties dialog box". 98 SE/Me and 2000 later say "Use transition
  effects for menus and tooltips" (KB300041; Windows 2000 Resource Kit
  `NoChangeAnimation`, https://learn.microsoft.com/en-us/previous-versions/cc959466(v=technet.10)).
- AnimateWindow (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-animatewindow):
  "Typically, an animation takes 200 milliseconds to play". Roll, slide,
  collapse/expand (AW_CENTER) and alpha fade; minimum Windows 98/2000.
- DrawAnimatedRects (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects):
  IDANI_CAPTION, "the window caption will animate from the position specified
  by lprcFrom to the position specified by lprcTo. The effect is similar to
  minimizing or maximizing a window." Frame count and timing are not documented.
- "Layered Windows" (Jan 2000, https://learn.microsoft.com/en-us/previous-versions/ms997507(v=msdn.10)):
  "a transition effect shouldn't take longer than 200 milliseconds"; the Start
  menu fade is AnimateWindow on a layered window.
- Windows UX guidelines, animations
  (https://learn.microsoft.com/en-us/windows/win32/uxguide/vis-animations):
  under 200 ms (100 ms for frequent operations), never under 50 ms. "users can
  interact while the animation is running", and "Good animations don't harm the
  user's productivity by blocking users from other interactions".
- Wine (github.com/wine-mirror/wine): DrawAnimatedRects is a FIXME stub;
  AnimateWindow only shows/hides; SPI_GETANIMATION reports iMinAnimate 0.
- Aqua Human Interface Guidelines, June 2002
  (https://daringfireball.net/misc/2026/07/2002%20Aqua%20Human%20Interface%20Guidelines.pdf).
  p.97: "Sheets are displayed as an animation that appears to emerge from the
  window's title bar"; "Sheets should emerge from a definite visual edge".
  p.80: "In Mac OS X, the actual window contents are displayed at all times,
  rather than only the window outline displayed in Mac OS 9". p.87: the
  window "minimizes into the Dock". The HIG does not name Genie/Scale timings.
- NSWindow animationResizeTime
  (https://developer.apple.com/documentation/appkit/nswindow/animationresizetime(_:)):
  NSWindowResizeTime defaults to 0.20 s per 150 pixels.
- Carbon `MacWindows.h` (HIToolbox): kWindowZoomTransitionEffect "Finder-like
  zoom rectangles", kWindowSheetTransitionEffect (CarbonLib 1.5), and
  kWindowSlideTransitionEffect. Fade and Genie transitions are 10.3 and later.
- Metacity 2.30 `src/core/effects.c`: minimise only, a 3 px outline (shaped
  window, or GXinvert on the root under a server grab), 0.25 s at a 15 ms
  timer, linear. xfwm4 has no minimise animation. Compiz animation plugin
  defaults: zoom 200 ms for windows/dialogs, fade 150 ms for menus/tooltips,
  magic lamp 300 ms.
- The S3 Savage driver above: no Composite, so the engine can do neither alpha
  blending nor scaled blits. Fades and genie-style scaled window images are CPU
  work per frame, which the owner forbids ("never software full-frame redraws").

## 3. Design

**Form.** Windows 98's caption animation (DrawAnimatedRects IDANI_CAPTION),
with the Finder's zoom-rectangle trail. Two caption bands, each the top of a
rectangle interpolated from the start rectangle to the end one. The leading
band is in the active title colour, the trailing one a 1/8 time step behind in
the inactive caption colour. Each band is as tall as a title bar (an eighth of
its rectangle when that is less, never under 4 rows) and has a 1 px light last
row, so it reads over light and dark pixels. Timing: 200 ms, smoothstep
(3t²−2t³), one position per refresh on the animation's own clock (`desktop.c`
wakes at `started + n·16.7 ms`), and the animation is exempt from the 30 fps
small-damage cadence.

**Cost model.** Only the bands are damaged: full-width rows, which the
compositor presents as engine FILLs. The rows a band leaves are restored from
the RAM frame (whole-row wallpaper cache copies, or row uploads). No window
image is redrawn or scaled. A window dragged meanwhile still moves by engine
copy, because the bands are copy occluders (`compositor.c` `copy_occluders`).
The old `!d->animation.active` guard in `desk_move` is removed.

**What animates.**

| event | from → to | kind |
| --- | --- | --- |
| minimise | window frame → its taskbar button | `minimise` (Mac "minimizes into the Dock") |
| restore from the taskbar | button → frame | `restore` |
| maximise / restore | old frame → new frame | `maximise` / `restore` ("smooth maximise") |
| a launched program's first window (first frame after a launch) | its centre (1/8 size) → frame | `open` (Carbon zoom without a source rectangle) |
| a dialog owned by an animated window (CREATE_WINDOW `owned_sub`) | a 4-row band at the bottom of the owner's title bar → the dialog frame | `sheet` (HIG p.97) |
| close of a window that animated open | frame → centre, or a sheet back to the owner's title bar | `close` / `sheet` |

Menus, lists, tooltips (no-activate popups), minimised windows and the shell's
own built-in windows do not zoom. Built-in windows open at once, as on Windows 98.

**Input is never held.** The animation only decorates. The window's state,
pixels, focus and input change at once, like Mac OS X's live window contents
(HIG p.80). Rejected: keeping a window out of the scene until its band arrives.
Real windows would vanish for 200 ms, pointer hit tests would have to diverge
from what is painted, and every frame a test captures without advancing time
showed an empty desktop (interaction replay, checked).

**Menus.** The existing roll (Windows 98's menu animation, 6 steps over
120 ms) now damages only the rows each step reveals: Start/shell menus in
`shell.c`, and drop-downs drawn in an application's canvas in libdeskui
`du_tick`, which used to invalidate the whole application window six times. The
shadow is added on the last step, so each menu pixel is composed once. Fades are
not offered: Windows 98 had none, and alpha needs per-frame CPU blending on this
engine.

**Switch.** Display Properties > Effects, "Animate windows, menus and lists" (the
Windows 98 wording, KB187222; Italian "Anima finestre, menu ed elenchi"). It
sets the menu animation (`AP_MENU_ANIMATION`) and the window animation together.
The window animation is stored inverted (`AP_NO_WINDOW_ANIMATION`, 16) so saved
appearance records keep it on. Programs set either alone: SPI_SETMENUANIMATION
(0x1003), or SPI_GET/SETANIMATION (72/73, ANIMATIONINFO.iMinAnimate, cbSize 8),
which now read and write the same appearance record. On by default, always off
in Safe Mode. Remote sessions: CiukiOS has no remote display session yet; when
one exists, `desk_animations_enabled` is the single place to add it.

**Record.** One line per finished animation on the console, for example (T23
model, 800×600 photo window):
`[desktop] animate kind=minimise frames=12 ms=225 fps=53 frame_max_us=41987 composite_us=59078 present_us=38504 scene_px=1171851 engine_ops=7 replay_kib=609`.
The first frame carries the window's own change (the exposure behind a
minimised window, a repaint at the new size); the band frames follow at the
refresh rate.

## 4. Measurements (host model, T23 profile, `deskaccel_test.c` `animations`, every frame checked against the software scene)

| animation | frames | span ms | first frame ms | band frame avg / max ms | band frame px | engine ops / band frame |
| --- | --- | --- | --- | --- | --- | --- |
| minimise 800×600 | 12 | 225 | 42.0 | 5.07 / 10.95 | 56,183 | 18.5 |
| restore 800×600 | 12 | 206 | 39.6 | 4.93 / 7.74 | 67,940 | 12.2 |
| maximise | 11 | 219 | 52.1 | 1.81 / 2.01 | 27,011 | 5.8 |
| restore from maximise | 11 | 221 | 53.8 | 2.04 / 2.29 | 26,538 | 5.6 |
| open 800×600 | 12 | 220 | 36.8 | 2.76 / 4.31 | 38,149 | 8.9 |
| close 800×600 | 12 | 220 | 37.1 | 2.93 / 4.57 | 38,554 | 9.3 |
| sheet 360×200 | 14 | 233 | 1.7 | 1.08 / 1.79 | 14,358 | 5.2 |
| minimise while dragging a 400×300 window | 11 | 207 | 43.0 | 9.47 / 19.52 | 82,673 | 31.6 |

Dragging during the minimise: worst input-to-frame 32.2 ms after the first frame
(under two refreshes), with the window still moved by engine copy.

Alternatives measured on the same scenario (maximise over a photograph is the
expensive case):

| form | band/outline frame avg / max ms | engine ops / frame |
| --- | --- | --- |
| 3 outlines with 2 px edges + caption | 13.85 / 29.91 (minimise) | 246 |
| 2 outlines with edges + caption | 9.54 / 13.58 (minimise); 21.7 / **55.3** (maximise) | 194; **672** |
| 1 outline with edges + caption | 4.65 / 8.54 (minimise) | 64 |
| 2 caption bands (chosen) | 5.07 / 10.95 (minimise); 1.81 / 2.01 (maximise) | 18.5; 5.8 |

Thin vertical edges over photographic pixels are one WRITE record per row.
Several nested outlines also split the damage region past `DESK_DAMAGE_MAX`
(32), which collapses it into bounding boxes and recomposes window interiors.

## 5. T23 records to read

- `[desktop] interact kind=drag …` now ends with `move_us= expose_us= damage_us=
  flush_us= replay_kib= input_lag_avg_us=`. Expect `present_us/frames` to drop
  from 16-20 ms to about 8-13 ms for the drags of drag-2056, `fps` 50-60, and
  `spin_us` well below 4 ms a move.
- `[desktop] animate kind=… frames=… ms=… fps=… frame_max_us=…`, one per
  minimise/restore/maximise/open/close/sheet. Expect 11-14 frames in 200-235 ms
  and `fps` 50-60. `frame_max_us` is the first frame (exposure or repaint),
  40-55 ms for an 800×600 window.

## 6. Limits and open points

Round 2 (§7, 2026-11-20) closes the first, second and fourth points below
and the Win32 sheets; the input-lag bound is in §7.3.

- A fast drag (3,000 px/s) of an 800×600-1000×640 photo window stays at about
  50 fps in the model: the engine copy (13 ns/px) plus the beam constraint.
  Options, all needing a decision: a 16 bpp desktop on the Savage IX (Windows 98
  ran 8 MB laptops at High Colour; halves copies and uploads), or EXA's
  MarkSync/WaitMarker model (the kernel returns before the engine is idle and
  syncs before the next CPU access; composition overlaps the copy). That second
  option is an executor change.
- The first frame of a minimise/maximise (40-55 ms for 800×600) is the window's
  own exposure or repaint, not the animation. It delays the band frames by two
  refreshes.
- Tooltips appear at once. A Windows 2000-style tooltip roll would use the
  menus' row-by-row damage. (Round 2 fades the shell's tooltip in; §8 fades
  the tooltips of programs, toolkit and Win32, in and out.)
- Win32 (v3) windows get the open zoom only when their first frame follows a
  launch; owned Win32 dialogs do not unroll as sheets (the hook is the native
  CREATE_WINDOW path).

## 7. Round 2 (fx-deskmotion2, 2026-11-20)

Lead decisions of 2026-11-20: big-window drags at 60 fps by letting the
composition overlap the engine copy with EXA's marker model, 32-bit colour
kept; input lag under one frame in the worst case; the shell's own windows
zoom too; the caption-band form accepted. Not-done items closed: tooltip
fade, owned Win32 dialogs as sheets, no 40-55 ms first frame on minimise
and maximise. Report: `build/codex/deskmotion2-report.md` in the lane
worktree.

### 7.1 Sources

- xorg-server 1.7.7 (`build/downloads/batch2/xorg-server-1.7.7.tar.bz2`,
  SHA-256 54c4d32b…, as `third_party/xorg-server-headers/UPSTREAM.json`):
  `exa/exa.h` 547-574 (MarkSync "returning an driver-defined integer marker";
  WaitMarker "waits for all rendering before the given marker … If the
  driver does not implement MarkSync(), marker is meaningless, and all
  rendering by the hardware should be completed"); `exa/exa.c` 1058-1066
  exaMarkSync (needsSync, lastMarker), 1077-1085 exaWaitSync (WaitMarker
  only when needsSync), 338 exaWaitSync in ExaDoPrepareAccess (before CPU
  access to offscreen memory); `exa/exa_accel.c` 359 and 506 exaMarkSync
  after DoneCopy in exaCopyNtoNTwoDir and exaHWCopyNtoN: an accelerated
  copy returns without waiting.
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream`):
  `src/savage_exa.c` 162 `WaitMarker = SavageEXASync`, 197-201
  SavageEXASync = `WaitIdleEmpty` (no MarkSync: one marker means "all
  queued work"), 507 and 562 exaMarkSync after the BCI uploads.
- Tooltip fade: SystemParametersInfo SPI_GETTOOLTIPANIMATION/
  SPI_GETTOOLTIPFADE ("Windows 2000", not on 98/Me; MSDN archive of §2),
  "Layered Windows" (MSDN, January 2000: transitions within 200 ms),
  KB300041 ("Use transition effects for menus and tooltips"). Compiz fades
  tooltips in 150 ms.
- Sheets: Aqua HIG (June 2002) p.97, as §2.

### 7.2 What changed

**Kernel: EXA markers.** `CIUKI_ACCEL_COPY_MARK` (18) is COPY that returns
once the copy is queued: a marker > 0 (exaMarkSync), or 0 when the copy
completed first. `CIUKI_ACCEL_WAIT_MARKER` (19) waits for a marker
(WaitMarker): the microseconds waited, 0 for a marker already proven,
-EINVAL for one never returned, -EIO when the engine does not finish
within the driver's bounded wait (quarantine, as every synchronous
request). `CIUKI_ACCEL_QUERY` sets `CIUKI_ACCEL_CAP_MARKERS` (4) when the
driver has `accel_ops.copy_mark`. fbdev waits for an outstanding marker
before a batch (`batch_begin`) and every CPU path already syncs the engine
first; the Savage owner (`owner.c copy_mark`) runs the same upstream
Prepare/Copy/Done without SavageEXASync, leaves `cpu_safe` false, and
`settle_marked` waits for the queued copy before the 3D DRM queue, the DRM
give-back packet and the cache transfer (exaWaitSync before anything that
is not queued engine work). With a 3D batch in flight it copies
synchronously. Other drivers have no `copy_mark`: COPY_MARK is then the
synchronous copy and returns 0. Numbers: the highest ACCEL operation on
`main` is 14 (CACHE_EPOCH); 15-17 (VBLANK, FLIP, REFRESH) are on the
integration branch; 18 and 19 are the next free. `[accel] driver=savage …`
gains `marked=`.

**Desktop.** With markers, the move copy is queued before the frame is
composed (`compositor.c present_move`, after the flip decision and the beam
schedule as before), the exposure is composed while the engine copies, and
`marker_wait` waits before the first screen access; no marker outlives its
frame. Band plans are sized against the beam with the engine's queued
time (`accel_backend.c band_sizes`). The phase lock learns the scheduler's
wake lateness (the largest recent, decaying, at most 4 ms) and starts that
much earlier: in the model a frame woken 1 ms after its retrace found the
beam inside a 1000×640 window and waited 14 ms (a dropped frame).

**Animations start from the frame on the screen.** At an animation's first
frame the window's own change (damage boxes of at least 65,536 px: the
exposure behind a minimised window, the repaint at the new size, a launched
window's first content) is held and composed in slices, top first, over the
band frames; the screen keeps the pixels it showed there, which no copy
reads (`reveal_frame`). Nothing is held while the magnifier is shown (it
paints from the RAM frame). An animation ended early (another starts, or
`desk_animation_finish`) composes the rest at once.

**The shell's own windows zoom** (About, Run, Shut Down, messages,
Properties, Browse, …; a sheet when owned); only the "Shutting down"
status window appears at once. Screens captured for review settle first
(`compositor_capture.c` calls `desk_animation_finish`).

**Owned Win32 dialogs** (an overlapped v3 window with an owner) unroll as a
sheet from the owner's title bar each time they are shown, created visible
or shown after a hiding PLACE (DialogBox pages), and roll back up when
EndDialog hides them. Tool windows and popups appear at once.

**Tooltip fade.** The hover tooltip fades in over 150 ms in 9 steps, one a
refresh, blended per channel over the pixels below it (a few thousand
pixels: microseconds of CPU, unlike a window). It follows the menus' switch
(Effects > "Animate windows, menus and lists"), never in Safe Mode.

### 7.3 Measurements (T23 model, `deskaccel_test.c` t23 profile)

Before = HEAD 073e4e3e7 (round 1); "no markers" = this code with
`DESKACCEL_NO_MARKERS=1` (a kernel without the operations). fps / frame ms /
input-to-frame average and maximum ms; no torn frames in any run.

| drag | speed | before | no markers | after |
| --- | --- | --- | --- | --- |
| About 546×420 | 1 | 60.0 / 5.10 / 16.8 / 24.1 | 60.0 / 5.15 / 16.5 / 23.4 | 60.0 / 4.12 / 15.6 / 22.6 |
| photo 800×600 | 1 | 58.7 / 10.14 / 22.1 / 38.9 | 60.0 / 10.10 / 21.8 / 27.9 | 60.0 / 8.38 / 20.1 / 26.8 |
| photo 1000×640 | 1 | 55.7 / 13.07 / 26.1 / 61.3 | 60.0 / 12.67 / 24.5 / 31.5 | 60.0 / 10.75 / 22.0 / 28.1 |
| About 546×420 | 3 | 59.3 / 6.78 / 18.7 / 38.8 | 60.0 / 6.64 / 18.5 / 26.4 | 60.0 / 4.70 / 16.5 / 23.4 |
| photo 800×600 | 3 | 49.3 / 15.42 / 31.0 / 63.4 | 57.3 / 13.10 / 25.9 / 44.8 | 60.0 / 9.26 / 20.8 / 27.6 |
| photo 1000×640 | 3 | 50.3 / 14.73 / 29.4 / 47.4 | 59.3 / 12.60 / 24.3 / 43.0 | 60.0 / 11.13 / 22.6 / 30.5 |

Speeds 2 and 4 also hold 60.0 fps with the markers (worst 29.1 ms).

Animations (800×600 window): first frame 37-54 ms before, now a band frame:
`frame_max_us` 9.6 ms (minimise), 9.5 (restore), 5.9 (maximise), 6.4
(restore from maximise), 7.0 (open), 7.1 (close), 1.8 (sheet); 13-14
frames in 217-235 ms at 59-60 fps. Minimise while dragging a 400×300
window: 25.8 ms worst frame (two refreshes), as in round 1.

**The input-lag bound.** The model's input lag is the time from the oldest
input a frame shows to that frame's end. A tear-free display shows one
window position per refresh, so a frame samples the pointer once a
refresh: an input that arrives just after a sample waits up to one refresh
(16.7 ms, plus the scheduler's wake lateness) for the next, and is then on
the screen after that frame's own work (the engine copy, 6-8 ms for these
windows on the Savage IX at 32 bpp, and the exposure). The worst case is
therefore one refresh plus the frame's work, for any tear-free 60 Hz
design; under one refresh is reachable only with no work per frame or with
more than one position per refresh (tearing). Measured: every input is
sampled by the next refresh's frame (`input_to_sample_max_ms` 17.3-18.5
with the model's 0-2 ms lateness) and on the screen within that frame's
work (worst 22.6-30.5 ms, asserted under two refreshes); the average is
15.6-22.6 ms. The target "under one frame in the worst case" needs the
decision recorded in the report.

## 8. Tooltip fades for toolkit and Win32 tooltips (fx-followups1, 2026-11-20)

Round 2 (§7.2) faded only the shell's own hover tooltip, and only in. Open
point of §6: "Tooltips appear at once". This closes it for the tooltips of
programs and adds the fade out.

### 8.1 Sources (researched 2026-11-20)

- Tooltip Control Styles (Microsoft Learn, "Tooltip Control Styles"):
  `TTS_NOFADE` (0x20) "Does not use fading effects when displaying or hiding a
  tooltip"; `TTS_NOANIMATE` (0x10) is the slide/roll effect. Windows 2000 and
  later; the Windows 98 comctl32 has neither fade nor the bits. Wine 10.0
  `dlls/comctl32/tooltips.c` ignores both (its tooltip appears at once), so the
  fade is the desktop's, not comctl32's: the pinned Wine comctl32 runs
  unchanged and `TTS_NOFADE` is read where the window is described to the
  desktop (user32 `u32_style`).
- SPI_GETTOOLTIPANIMATION / SPI_GETTOOLTIPFADE and KB300041 ("Use transition
  effects for menus and tooltips"), "Layered Windows" (transitions within
  200 ms), Windows UX guidelines (under 200 ms, 100 ms for frequent
  operations): §2 and §7.1. A tooltip is the most frequent transition on the
  screen, so it fades in over 150 ms (the §7.2 value, 9 steps) and out over
  100 ms (6 steps).
- Compiz fades tooltips in 150 ms (§2).

### 8.2 Design

One mechanism for every tooltip the desktop shows, whoever draws it:

- **Marking.** `DESK_V3_TIP` (protocol.h, 262144) on a POPUP window: no frame
  bit, valid on v3 windows (CREATE_WINDOW, PLACE) and on owned no-activate
  pop-ups (OWNED_WINDOW), never with DESKTOP or MODAL (the parser refuses the
  other forms). libdeskui marks the pop-up it creates for a tooltip
  (`DU_POPUP_TIP`: `popups_sync_view`); menus, combo lists and What's This?
  text stay unmarked. user32 `u32_style` marks a `tooltips_class32` popup
  window unless its style has `TTS_NOFADE`. The shell's own tooltip is the
  desktop's draw_tooltip.
- **Fade in.** When a marked window appears (owned pop-up created, or a v3
  PLACE that shows a hidden window: `v3_shown`, the same latch the sheet
  animation uses) `client.c desk_tip_in` stamps `tip_in_ns`. The compositor
  composes the window over what lies below it: `window()` saves the pixels under
  the window's outer box, draws it (`window_draw`, the former `window`) and
  blends them back, `out = under + (tip - under) * a / 256`, `a = step * 256 / 9`.
  A moving PLACE of a visible tooltip does not restart it.
- **Fade out.** When a marked, visible window goes (v3 PLACE that hides it,
  or `desk_drop_client`) `desk_tip_out` keeps the pixels the RAM frame shows
  in its outer box (a ghost, at most 256 K pixels, two at a time) and the
  compositor blends them over the new screen after the windows and the shell
  overlay (`tip_ghosts`), `a = 256 - step * 256 / 6`. The shell's tooltip
  does the same from `tooltip_hide` (`desk_tip_ghost_box`), from what it shows
  at that moment, so a tooltip hidden half way through its fade-in fades out
  from there.
- **Clock and cost.** One step a refresh: `desk_tip_tick` (in `desk_tick`)
  damages the box when the step changes and `desk_tip_deadline` wakes the loop
  for the next one (`desktop_pause_ns`), as the shell tooltip's fade does. A
  tooltip is a few thousand pixels, so the CPU blend costs microseconds, unlike
  a window; while a fade runs the client-only fast path is off (`client_only`
  returns -1 when `desk_tip_active`), so every frame goes through the
  blending painter. The VRAM span path compares RAM pixels with the cached
  window rows, so blended rows never match and are sent as rows; pop-ups are
  not cached in VRAM anyway (`vram_window_ok`).
- **Switch.** The shell tooltip's: `desk_tooltip_fades` (Effects > "Animate
  windows, menus and lists", the menu animation bit; never in Safe Mode).
  With it off, or in Safe Mode, no clock starts and no ghost is kept: the
  tooltip appears and goes at once.

### 8.3 Evidence

Host frames, looked at (T23 model not needed: the blend is a per-pixel rule):

- `tests/host/desktop/owned_dialogs_test.c test_tooltip_fade`: a real libdeskui
  tooltip on the production desktop. Frames `tooltip-fade-in-1/5/9` and
  `tooltip-fade-out-1/3/5` (set `CIUKI_OWNED_FRAMES=<dir>` for PNGs): in 1 of 9
  the text and the outline are a faint trace over the button's background, in 5
  of 9 the tooltip is mostly there, 9 is the old opaque frame; out 1 of 6 is
  nearly opaque, 3 half, 5 a trace, and the screen after the sixth step equals
  the screen without the tooltip. The test asserts the tooltip's distance from
  that screen: step 1 < step 5 < step 9 (step 1 under a fifth of step 9), and
  out 1 > 3 > 5 > 0, and the style bit on the toolkit tip (not on menus).
- `tests/host/desktop/v3_test.c win32_tooltip_fade`
  (`CIUKI_TIP_FRAMES=<dir>` for PPMs): a Win32 tooltip window created hidden,
  shown, moved, hidden, shown again and closed; the same frame comparisons;
  a window without the bit, the Effects switch off and Safe Mode appear at
  once. The existing frame goldens (`v3-goldens.json`) are unchanged.
- `tests/host/win32/user32/user32_test.c test_tooltip_fade_style`:
  `tooltips_class32` gets the bit, with `WS_BORDER` too; with `TTS_NOFADE`, a
  captioned window and other pop-ups do not.

### 8.4 Limits

- The toolkit's in-window fallback (menus, lists and tips drawn inside the
  window canvas when the desktop refuses pop-up windows) shows its tooltip at
  once, as before.
- A tooltip whose text changes while visible is re-created by the toolkit (a
  new pop-up) and fades in again; Windows keeps one tooltip window.
- Win32 tooltips that a program shows by moving an already visible window
  (TTM_TRACKPOSITION) do not fade; only a hidden-to-shown change does.

## 9. Opening, showing and closing in order (fx-deskopen, 2026-11-20)

Directive: `docs/directives/fx-deskopen.md` (owner on upd12h, identity a71d0ddb: "se apro About il
caricamento lagga e disegna pezzi alla volta e poi fa inutilmente l'animazione dopo, quando la finestra è
già aperta; stessa cosa con Files"). Report: `build/codex/deskopen-report.md` in the lane worktree.

### 9.1 What the owner saw (private log, read in place)

`legacy/local/physical/unknown/net/boot-000036-a71d0ddb-3a9824f238ee66f6.log`:

| record | evidence | cause |
| --- | --- | --- |
| line 1599-1608 (Files) | `focus ... app=files` at window_tick 105499 ms, `first-frame ... window_ms=273 paint_ms=683` at 106192 ms, then `animate kind=open frames=8 ms=235 fps=34 frame_max_us=46000 engine_ops=0 replay_kib=2728` | the window was on the screen from CREATE_WINDOW (WM-22: frame plus erased client area) for 683 ms; its open zoom started at its first DAMAGE (round 1), over the visible window |
| lines 19543-19549, 19673-19679 (About) | `animate kind=open frames=5 ms=201 fps=24 frame_max_us=44000 composite_us=120000`; `frames=4 ms=329 fps=12 frame_max_us=111000 composite_us=204000` | round 2 (§7.2) composed the window's first content in slices, top first, over the band frames ("draws pieces at a time"); About repainted its whole page (and box-filtered its 256x256 portrait) once per damaged box: each band row, each slice |
| lines 1616, 19729, 15852 | open zooms of 635k-867k composed pixels at 30-34 fps, `engine_ops=0`, 2-3 MiB replayed | the slices were CPU WRITE replays of the window's content, as many frames as the zoom |
| `[files] startup ... widgets_us=465000` (cold) / `120000` (warm); `[storage] vfs_hold drive=C ms=114 task=files#90 op=read read_bytes=65536` | Files start-up | on the host the same stage is 163 us (x32 CPU factor of `files_perf_test.c`: 5 ms): the T23 time is file I/O (icon store index and images, 10 reads, 207 KB, per process) under the VFS lock |

### 9.2 Sources (researched 2026-11-20)

- AnimateWindow (Microsoft Learn, https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-animatewindow):
  it fails "If the window is already visible and you are trying to show the window"; "The window procedures
  for the window and its child windows should handle any WM_PRINT or WM_PRINTCLIENT messages": the show
  animation is of a window not yet on the screen, painted for the effect; "Typically, an animation takes
  200 milliseconds to play".
- DrawAnimatedRects IDANI_CAPTION and the Aqua HIG (sheets p.97, live window contents p.80): §2 and §7.1.
  Carbon's zoom transition (§2) starts from a source rectangle (the Finder's icon) or the window centre.
- Windows 98 Resource Kit (`build/rskt`, searched for "animat"): no statement on the order of window
  animation and painting (only the boot logo, Active Desktop items and DirectAnimation).
- xorg-server 1.7.7 EXA `exaOffscreenAlloc` (§1, §7.1): the off-screen areas the hold's rows use.

### 9.3 Design

**The hold** (`compositor.c` `desk_hold_*`, `struct desk_hold` in `desktop.h`). An animation that changes a
window's place on the screen keeps, inside the window's box, what the screen showed when it began (`under`,
taken from the RAM frame, which is the screen there: a valid presented frame, no stale engine move, no
magnifier). The scene there is that frozen image with the bands over it (`scene()`), so any frame (and any
oracle composition) shows exactly that. The scene after the change is composed off screen into `next`, top
first, a bounded slice a frame (the rest divided by the refreshes left); each slice is also written into
off-screen video memory (`DESK_VRAM_HOLD`, as many of the box's rows as the EXA manager can place: the
wallpaper keeps its screen of rows locked). Damage inside the box meanwhile (the program's later paints, the
clock) re-composes those whole rows (`hold_note`), never reaching the screen early. `desk_hold_commit`
copies `next` into the RAM frame and presents the box in one frame: the rows in video memory by one engine
copy each run, without the comparisons a cache row needs (`present_hold`), the rest as ordinary rows.

| event | hold | the window on the screen |
| --- | --- | --- |
| launched program, first DAMAGE | box = its outer box, commit when the zoom ends | not before the bands arrive, then whole |
| launch click (desktop.c `launch_bind`) | none: `desk_animate_launch` zooms from the pointer towards the next cascade place | the first frame that comes during it turns the bands to the window and it appears when they arrive; one that comes later appears at once, no second zoom |
| a built-in window (About, Run, ...), an owned dialog (sheet), a Win32 dialog shown again | as an open | as an open |
| restore from the taskbar, maximise, restore from maximise | union of old and new outer boxes, commit at the end | old state until the bands arrive |
| close, minimise | the window's box, commit as soon as the scene behind is composed (`DESK_HOLD_ASAP_FRAMES`, 4) | whole, with the bands over it, then gone in one frame |

An open, restore or maximise whose hold is refused does not animate: the window appears in one frame.
A launched window (native, or a Win32 window the kernel feeds) is out of the scene (`desk_client_pending`:
no pixel, no hit test) until its first DAMAGE; after `DESK_OPEN_PLACEHOLDER_NS` (3 s) without one it shows its
complete placeholder (frame and erased client area, as fx-bc-ux1), and its content then replaces it in one
frame, without a zoom over it. Keyboard focus goes to it at creation (type-ahead), as before.

Interactions: a window dragged across a held box commits the hold that frame and composes the dragged
window's old and new places (`hold_frame`); the held window itself moving or growing (a built-in window laid
out again, About's facts, a dialog's Details panel) drops its copy and grows the hold (`hold_extend`); the
magnifier or a whole-frame repaint drops the hold and composes the box; a display that lost its contents
(a lease or full-screen session returned) gets the held box repainted as its frozen image; arranging windows
(Cascade, Tile, Minimize All) ends the running zoom first. A hold is committed only inside a frame
(`hold_frame`): between frames the RAM frame must stay what the screen shows (the batch presenters capture it
as the old pixels when a frame begins), so an animation interrupted by another, or ended for a screen capture
(`desk_animation_finish`), has its box composed with the next frame instead. A software pointer's save-under
supplies the frozen image's pixels under it and is refreshed from the committed scene. Animations off
(Effects, Safe Mode) keep the old behaviour: no zoom, the window appears in the frame after its first DAMAGE,
complete.

**About.** The portrait's box filter is computed once per size and copied for the clipped rows
(`about_ui.inc`); a band row of About now paints in 0.011-0.014 ms on the host instead of 0.171 ms, and the
held open composes About once, off screen, instead of once per band and slice.

**Records.** `[desktop] first-show pid= window= zoom= zoom_to_show_ms= partial_frames= placeholder=
click_to_show_ms=` after each `first-frame` (built-in windows too, with the desktop's pid);
`[desktop] animate ... held= commit_us= over_window=`. The area self-test reads both for every check that
opens a window (`apps/areatest/model.c` `slice_windows`): figures `show_ms partial zoom zoom_to_show_ms anim
anim_fps anim_frame_max_us`, failures `partial_frame`, `zoom_over_window`, `anim_fps_low` (< 50),
`anim_frame_slow` (>= 20 ms). New check `shell.about` (About through the DESK_LAUNCH "about" request).

### 9.4 Measurements (T23 model, `deskaccel_test.c` animations, 800x600 window, every frame checked)

`DESKACCEL_ONLY=animations`; columns: frames, span ms, worst frame ms, commit frame ms, fps of the record.
"No pixel of the window before the zoom ends" is asserted on the scanout every frame (`shown_early`).

| animation | frames | span | worst frame | commit frame | fps |
| --- | --- | --- | --- | --- | --- |
| open | 13 | 200.0 | 12.21 | 12.21 | 61 |
| close | 13 | 216.7 | 14.83 | 14.83 | 59 |
| minimise | 13 | 216.7 | 15.35 | 15.35 | 59 |
| restore | 14 | 232.8 | 12.21 | 12.21 | 57 |
| maximise | 13 | 216.7 | 18.59 | 18.59 | 55 |
| restore from maximise | 13 | 216.7 | 19.29 | 19.29 | 55 |
| sheet 360x200 | 14 | 232.9 | 3.09 | 1.98 | 59 |
| minimise while dragging a 400x300 window across it | 10 | 200.9 | **75.57** | 75.57 | 49 |

Round 2's 5.9-9.6 ms worst frames (§7.3) showed the window's content in slices; the T23 recorded 12-35 fps
for the same opens. The commit frame (RAM copy of the box, then the engine copy of the rows in video memory
and the CPU rows of the rest) is the worst frame of every held animation. The drag case composes what is
left of the box in the frame the drag first touches it (decision in the report).

### 9.5 T23 records to check

- `[desktop] animate kind=open|close|minimise|restore|maximise ... fps=55-61 frame_max_us<20000 held=1
  commit_us<20000 over_window=0`.
- `[desktop] first-show pid=<p> ... zoom=1 zoom_to_show_ms=0-17 partial_frames=0 placeholder=0`: a window that
  is ready during its zoom from the click appears 0-1 refresh after the zoom ends; `zoom_to_show_ms` larger
  than 17 means the program was slower than the zoom (the zoom was the feedback).
- `ciuki-areatest`: every window check carries `show_ms partial zoom anim anim_fps anim_frame_max_us`;
  `shell.about` passes.

### 9.6 Limits

- A drag that crosses an *opening*, restoring or maximising window's box during its zoom still commits that
  hold (one frame composing what is left of it). A closing or minimising window's box is released instead
  (§9.7).
- The hold's video memory is the box's top rows that fit beside the locked wallpaper (512 rows at
  1024x768x32 on 16 MB); the rest is presented as CPU rows at the commit.
- The software pointer is drawn over the frozen image as usual; with it (not on the T23, which has the
  hardware cursor) a pointer shape change inside a held box shows at once.
- Start-up I/O of programs (Files: the icon store, 207 KB in 10 reads, per process; the VFS hold of
  114 ms) is not changed here: it needs a shared mapping of the icon store (kernel) or a startup cache.
- The window-model defect of the first round (randomized sequence 2, engine+cache) is fixed (§9.7).

### 9.7 Round 2 (lead review 2026-11-20 17:45)

1. **Stale rows beside a commit (window model, sequence 2, engine+cache).** The commit copies `next` into
   the RAM frame at the start of the frame; `scroll_plan` then took RAM for the screen's old rows and found a
   translation whose source rows lay inside the committed box, which the screen still showed frozen: an
   engine copy (src 23,93 to 23,68, 122x7) put 7 rows of the frozen image above the box. A commit frame now
   runs no plan that reads RAM as the screen (`direct_settling`: scroll plan, direct path, old-pixel
   commands). All five presenters, 6 randomized sequences: identical to a full redraw.
2. **A drag across a closing or minimising window.** The window-model case of the first round composed what
   was left of the box in one frame (75 ms). Now the part of the box the dragged window covers (its old and
   new outer boxes, their bounding box `hold.live`) is *released*: composed live as outside the box, while
   the rest stays frozen until the commit (`hold_frame` for an engine copy, `desk_hold_release` from
   `desk_move` for a recomposed move). Only newly released pieces are composed. When every frozen row of
   the dragged window's content at its old place equals its surface (`hold_proves`, the scroll plan's
   proof), the content is left to the engine copy; otherwise the copy is dropped and the window composed
   once. The close's off-screen slices give way to the drag (halved, less what the frame composes anyway,
   none in a releasing frame) and are sized to finish one refresh before the zoom ends, so the commit
   always has a frame of its own. The closing window leaves the screen where the drag passes, as under any
   window moved over it; elsewhere in one frame. The video memory rows stay valid for the frozen columns
   (a row is clean once no part of it is left to compose).
3. **Built-in windows and dialogs zoom in 120 ms** (`DESK_ANIM_DIALOG_NS`; About, Run, messages, owned
   windows, Win32 `WS_DLGFRAME` windows); programs keep 200 ms (AnimateWindow's typical 200 ms).
4. **Maximise and restore from maximise.** With EXA markers the commit's rows already in video memory are
   queued as marked copies (`hold_commit_early`, exaMarkSync) before the RAM copy and the rest of the frame;
   the frame waits for the marker before its first CPU access to the screen, as the drag's early copy does.

5. **An animation that interrupts a hold before its commit** (interaction golden `minimize-outline`: a
   minimise in the same turn as an unfinished unmaximise). The screen there still shows the interrupted
   hold's frozen image, not the scene, so a new hold over it froze a window-sized piece of the maximised
   window under the minimise bands. Now a new hold whose box meets the interrupted one is not taken: a close
   or minimise runs its bands without a hold (the window goes with the next frame), an open, restore or
   maximise is shown at once.

T23 model after round 2 (`DESKACCEL_ONLY=animations`; work = frame cost without beam, retrace and marker
waits):

| animation | frames | span ms | worst frame ms | commit frame ms |
| --- | --- | --- | --- | --- |
| open 800x600 | 13 | 200.0 | 8.70 | 8.70 |
| close 800x600 | 13 | 216.7 | 12.52 | 10.27 |
| minimise 800x600 | 13 | 216.7 | 14.21 (first) | 10.94 |
| restore 800x600 | 14 | 232.8 | 8.70 | 8.70 |
| maximise | 14 | 224.6 | 13.61 | 13.61 |
| restore from maximise | 13 | 216.7 | 14.31 | 14.31 |
| sheet 360x200 (120 ms) | 9 | 149.5 | 3.61 | 1.30 |
| minimise while dragging 400x300 across it | 13 | 225.7 | 19.56 (work 19.56, the drag copy's beam wait up to 6.80) | 6.85 |

The drag's input-to-frame maximum is 35.1 ms, of which up to one refresh is the drag copy's own wait for
the beam (fx-deskaccel round 6 `desk_accel_copy_wait`); unmodified HEAD 4ce2a93c8 measures 33.1 ms and a
25.8 ms worst frame for the same scenario with its piece-by-piece reveal.

## 10. Frames within a refresh on the hardware (fx-animhw, 2026-11-20)

Directive `docs/directives/fx-animhw.md`. Evidence, sources and measurements are in
`docs/validation/fx-animhw.md`. On T23 upd12j (dc333585) the 188 held animations ran at a median 36-38 fps
with 28-33 ms frames. The work missing from composite_us/present_us is the hold's slices: the CPU
composition, then the upload. The Savage upload is one BCI host-data band per row, each with an idle wait.
That work ran during the self-test, at the hardware's rates and under the self-test's own CPU load.

- **Slices bounded by time** (`compositor.c` hold_fit). Each frame composes and uploads only what fits in
  13/16 of a refresh beside the frame's other work. Both are measured in wall time on the machine. A zoom
  whose slices are late waits at its end position, one frame a refresh, at most DESK_ANIM_EXTEND_NS
  (250 ms). The commit is still one frame, and nothing appears before the zoom ends (section 9 unchanged).
- The hold takes off-screen rows in 16-row steps instead of eighths.
- The Savage uploads whole-DWORD rows several at a time, as EXA's UploadToScreen of a box does.
- The record gains `hold_us= gap_max_us= cpu_us= extend_ms=`.
- The host model has a calibrated `t23hw` profile (`deskaccel_test.c`). It fails on HEAD 27dbd0c44 and
  passes for the self-test's windows. Boxes taller than the free off-screen rows (800x600 windows,
  maximise) still have a 19-36 ms commit frame; that and the desktop's scheduling are open decisions.

## 11. Logon motion (fx-animfluid, 2026-11-21)

Directive `docs/directives/fx-animfluid.md`, owner clarification 11:08 ("animazioni e cambio schermata nel
login"). Until this change LOGON_UI had no motion: every change of its screens (Welcome, account selected,
password, Please wait / preparing the desktop, lock, Ctrl+Alt+Del menu, the session-end screens and back) was
an abrupt redraw. Evidence and figures: `docs/validation/fx-animfluid.md`.

### 11.1 Sources (researched 2026-11-21)

- Microsoft, *AnimateWindow function* (winuser.h): `AW_BLEND` "uses a fade effect"; `dwTime` "typically
  200 milliseconds" (<https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-animatewindow>). The
  Windows fade is the duration reference, as for the window zoom (section 3).
- Material Design 1, *Duration & easing* and *Movement*: entering elements use the deceleration curve
  ("ease out": they enter at full velocity and slow to rest), about 225 ms for an element entering on its own
  (<https://m1.material.io/motion/duration-easing.html>, <https://m1.material.io/motion/movement.html>).
  Microsoft's Fluent *Timing and easing* gives the same rule for entrances
  (<https://learn.microsoft.com/en-us/windows/uwp/design/motion/timing-and-easing>).
- Windows 98 Resource Kit (build/rskt, `wrkc09_4.htm`, `wrkc18_2.htm`): the logon dialog box appears at the
  start of the session and on every logon; there is no animation, so behaviour only (an immediate, always
  responsive dialog) is taken from Windows 98, and the motion follows the CiukiOS design language.

### 11.2 Motion specification

| Property | Value |
| --- | --- |
| What moves | Only the card's content (medallion, titles, tiles, fields, buttons, status, the top bar's buttons and clock where they change). The background, the bars, the card and its shadow are the same pixels on both screens and never move. |
| Screen change (`screen`) | Cross-dissolve from the image on the screen to the new screen. The outgoing content rises 8 px while it fades; the incoming content rises 8 px into place while it appears. Back, Cancel and Esc descend instead. |
| Console comes back (`show`) | Boot, lock, Ctrl+Alt+Del, log off: the first frame shows the bare card over the whole screen at once (no blank, no waiting for the content); the content then dissolves in, rising 8 px. A logging-off or shutting-down screen that continues the desktop's session-end card (identical pixels) does not dissolve. |
| Duration | 216 ms: 13 frames at 60 Hz (`LUI_MOTION_US`). |
| Easing | Cubic ease-out, `e = 1-(1-t)^3` (`lui_motion_ease`, 0..256). The opacity of the new screen is `e`; the drift is `8·(1-e)` px for the incoming and `8·e` px for the outgoing content. |
| First frame | Already one step in: the response to a key or click is visible in the next frame. |
| Input | Never held. Keys and clicks are processed during a dissolve; a new screen restarts the dissolve from the blended image that is on the screen, so nothing jumps. |
| Progress (`starting`, `loading`) | An indeterminate bar under the text: 240x6 track in `field_line`, a 72 px segment in `accent`, rounded; the segment glides end to end and back in 1.6 s with smoothstep velocity (`lui_marquee_offset`), at most 6 px a frame. Only its track is repainted. The session-end screens keep the desktop card's determinate bar. |
| Bands | The logon has no window bands: the window zoom's outline bands (sections 3-10) are unchanged by this section. |

### 11.3 Implementation

- `apps/logon/motion.h`: the motion model (ease, drift offsets, blend, marquee, frame statistics).
- `apps/logon/frame.c`: the dissolve. The compositor samples `shown`, the image on the screen. At a screen
  change the new design is painted, the difference with `shown` is boxed, and the rows of each run of
  differing rows (widened by the drift, as wide as their differences) are blended per frame and damaged only
  where the blended pixel changed. The drift moves a row only inside a plain run of the static layer (the card
  body), so the card's edges and corners stay still. A screen change repaints and compares only the old and new
  content bounds (`lui_content_bounds`), no longer the whole 640x480 design.
- `apps/logon/ui_main.c`: requests (`screen` when mode/view/session card change, `show` after RESYNC,
  ATTENTION, becoming visible and at start), 60 Hz pacing while a dissolve or the marquee runs (the next frame
  starts one 16.7 ms period after the previous one), input read every 8 ms otherwise (was 20 ms), and one record
  per dissolve: `[logon] transition kind=<show|screen> from=<mode/view|console> to=<mode/view> frames=<n> ms=<ms>
  frame_max_us=<us> cost_max_us=<us> damage_px_max=<px> first_us=<us> interrupted=<0|1> screen=<WxH>`.
  `frames` counts every frame; `first_us` is the trigger to the first frame on the screen (the response);
  `frame_max_us` the largest interval between the following frames.
- The static layer built before the first frame is no longer thrown away when the first surface opens
  (T23 d44cde08 boot 48: `builds=2 static_us=1073000` on the first logon frame).
- Self-test: check `core.logon_motion` (kind `logon`, `area-selftest.md`): 12-14 frames, no interval of 20 ms or
  more, a screen change's first frame within 50 ms.

### 11.4 Cost on the T23 (host model)

`tests/host/security/logon_motion_test.c` applies the counted-work model of `logon_latency_test.c` (Pentium
III-M 1.13 GHz, PC133, Savage IX AGP, 1024x768x32: blend 12 bytes and compare 8 bytes per recomputed design
pixel at 300/400 MB/s, compose 8 cycles and upload 4 bytes per damaged pixel at 100 MB/s) to every dissolve
frame: the largest frame (Welcome to password, 60,483 damaged px) is 9.2 ms of the 16.7 ms refresh. The
hardware figures come from the `[logon] transition` records of the trial machine.

### 11.5 Limits

- The logon-to-desktop hand-off: round 2 (section 12.4) — the desktop rises out of LOGON's last frame in strips
  (lead decision (a)); a whole-screen alpha fade costs about 30 ms a frame on the T23 CPU path (3 MB per frame at
  100 MB/s), so it was not taken.
- The dissolve blends on the CPU; LOGON_UI has no 2D engine ownership (render_hooks.c).

## 12. The window's own image (fx-animfluid round 2, 2026-11-21)

Directive `docs/directives/fx-animfluid.md`, lead decisions of 2026-11-21 12:10. Owner on the trial machine (image
d44cde08): "quando chiudo la finestra non si smaterializza seguendo l'animazione". Until this change the close,
minimise, open, restore, maximise and sheet animations were two caption bands (sections 3-10) over a window that
stayed whole and then vanished in one frame. Evidence and before/after figures: `docs/validation/fx-animfluid.md`.

### 12.1 Sources (researched 2026-11-21)

- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream`): `src/savage_bci.h` lines 52-61 list
  the whole BCI 2D command set (NOP, RECT, SCANLINE, LINE, LINE_LAST_PIXEL, BYTE_TEXT, NT_BYTE_TEXT, BIT_TEXT):
  **no stretch blit**; `src/savage_exa.c` line 174 "Composite not implemented yet". The chip's only scalers are
  the Streams Processor's secondary stream (`src/savage_streams.c`, used by Xv in `src/savage_video.c`) and the 3D
  engine (Mesa `savage` driver, Linux `savage` DRM). Round 1's report said the BCI had stretch blits: that was
  wrong, corrected here.
- The kernel's batch already carries an exact edge-sampled stretch (`CIUKI_CMD_SCALED` with
  `CIUKI_FILTER_NEAREST_EDGE`, advertised by `CIUKI_CAP_STRETCH`, driver hook `accel_ops.stretch_rect`); no driver of
  this tree implements `stretch_rect` today (`grep stretch_rect src/kernel/drivers`).
- AnimateWindow (`AW_BLEND`, `AW_CENTER`, typically 200 ms) and the Windows UX animation guideline (under 200 ms,
  never blocking input): sections 2 and 11.1. Material Design 1 *Duration & easing* (deceleration curve for
  elements that enter or move into place) and Fluent *Timing and easing*: section 11.1.
- Aqua HIG (June 2002) p.97, sheets emerge from the title bar; p.80, live window contents: section 2.
- The T23's measured rates: the kernel's row present 6.33 ns a byte (fx-deskmotion section 1, `[display] present
  … us=6078 bytes=960000`), composition 43 ns a pixel (drag exposures, upd12e) to 95 ns (menus, upd12j,
  fx-animhw), host-data uploads 40 ns a byte (fx-animhw).

### 12.2 Motion specification

| Property | Value |
| --- | --- |
| What moves | The window's frame box as the screen shows it (title bar, frame, content; no shadow), never an outline. No bands remain. |
| Close | The image shrinks from the frame into the window's centre (a rectangle of 1/8 its size), uncovering the scene behind it as it shrinks; opaque for the first half, then fades to nothing (smoothstep), gone at the last frame. |
| Minimise | The same image shrinks into its taskbar button, fading over the second half. |
| Open | The image grows out of the icon or menu row the launch was clicked on (the 32x32 box under the pointer; the window's centre when its first frame comes more than 5 s after the click, or without a click), fading in over the first 40 % of the time; at the last frame the real window takes its place (the hold's commit). |
| Restore from the taskbar | Out of the taskbar button into the frame, fading in like an open. |
| Maximise / restore from maximise | The image the screen showed (the old frame) stretches to the new frame, opaque; the window at its new size takes its place at the end. |
| Sheet (owned dialog) | Its image slides out of the owner's title bar (clipped at the bar's bottom edge), unscaled, and slides back in when it closes. |
| Easing | Open, restore, maximise: cubic ease-out `1-(1-t)^3` (the first frame after the click already shows the change, the motion settles into its end). Close, minimise, a sheet going back: smoothstep, so the first rings the image uncovers are thin (the scene behind them must be staged first) while the first refresh still shows the window smaller. Opacity: smoothstep. |
| Duration | 200 ms (12-13 frames at 60 Hz) for program windows, 120 ms for dialogs and the shell's own windows (section 9.7). |
| Scaling | Nearest sampling in 16.16 steps from the snapshot; below half size from a half-size box-filtered copy of it (the "reduced snapshot": a quarter of the reads, no aliasing of text). Blend (`out = under + (img - under)·a/256` per channel) only while the opacity is below 256, which is when the image is small. |
| Input | Never held: the window's state, focus and hit tests change at once (section 3). |
| Launch feedback | Before a launched program has a window there is nothing to move and no outline is drawn: the AppStarting pointer is the feedback, as on Windows 98. |

### 12.3 Implementation

- `client.c`: `animation_at` (place, size, opacity at an age; the part of the path drawn, `e_lo..e_hi`),
  `animation_start_held` (the image: `desk_sprite_take_screen` for close, minimise, maximise; `desk_sprite_take`,
  the window drawn alone over the frozen image, for open, restore, sheets), `desk_animate_launch` (remembers the
  clicked box), `desk_animation_hold_back`.
- `compositor.c`: `sprite_paint` (scaling and blend into the RAM frame, after the scene, as the bands were),
  `desk_sprite_damage` (the image's old and new boxes, muted for the hold), `present_sprite` (the image's rows as the
  kernel's row present instead of batch WRITE records the Savage's kernel replays on the CPU anyway).
- Close and minimise run a **sprite hold** (`desk_hold_begin_sprite`): the frozen image of the window is kept, the
  scene behind it is staged off screen (`next`), and `h->revealed` (a pixman region) is the part of the box the
  screen shows as `next`. Each frame (`sprite_hold_frame`) first stages what the image uncovers now (the box less a
  drag's released part less the opaque image), within the frame's budget (`sprite_fit`: 13/16 of a refresh less
  the frame's other work, at the staging rate measured on this machine); when that does not fit, the image stays
  where it was for this refresh (`desk_animation_hold_back`: the clock shifts by the refresh, `held_frames` and
  `extend_ms` grow; the screen keeps the last frame, nothing is composed again under the opaque image) and only
  what that place uncovers is staged; then what the next refresh uncovers, then the rest. The fade needs the
  whole box staged, so the gate covers it. The hold commits when the motion ends (`hold_commit_sprite`): only the
  last image's rows are presented, everything else is on the screen already. No off-screen rows are taken for a
  sprite hold (their 40 ns-a-byte host-data upload was the T23's dearest step).
- Open, restore and maximise keep the at-end hold of section 9 (the window is never on the screen before its
  motion ends); the image is drawn over the frozen image.
- **Frame budget** (`animation_cap`, `desk_sprite_budget_px`): on the CPU path an image costs about 40 ns a
  drawn pixel on the T23 (nearest sampling into the RAM frame plus the 25.3 ns row present), then the rate measured
  on the machine (`sprite_learned_ps`: the time of `sprite_paint` and its row present over the pixels drawn,
  smoothed). An image may take `DESK_SPRITE_FRAME_NS` (15/16 of a refresh): 364,000 pixels at 40 ns, about 356,000
  at the T23 model's 43.9 ns. A close or minimise repaints the window's whole box in its first moving frame (every
  pixel is either the scaled image or the scene it uncovers), so a window whose frame is larger than the budget
  draws no image (`desk_hold_plain`, the record's `cap=0`): it stays whole until the scene behind it is staged in
  slices within the frame budget and then goes in one frame (fx-deskopen's order, without the bands), never one
  long frame composing the exposure. An open, restore or maximise draws the part of its path whose image fits and
  its real window takes the place of the image at the end (the record's `cap`, permille of the full-size end's
  scale); with no drawable part (maximising a window whose frame is already above the budget) its hold alone runs
  (120 ms, the window at its new size composed off screen and shown in one frame). The self-test's program windows (656x477, 608x455: frames of 334,000 and 288,000 pixels)
  are within the budget at every size.
- **Staging budget** (`sprite_fit`, `hold_fit`): beside an image frame, the scene is staged only in what the
  frame's own work leaves of 13/16 of a refresh: the image's damage at the image's rate, other damage outside the
  hold at twice the composition rate (it is composed and presented), measured rates of this hold (one minimal
  slice a frame until measured: an earlier hold's rate may belong to another kind of scene). A motion whose
  slices fall behind waits at its end (opening kinds) or holds its place for a refresh (closing kinds), at most
  `DESK_ANIM_EXTEND_NS` (250 ms) in all; after that what the image uncovers is staged in the frame that needs it,
  so the motion always ends (a replay at 300 ms a desktop turn, `test_desktop` `slow-desktop`, held a close
  forever before this bound: damage inside the box every turn kept re-dirtying its staged rows).
- **No off-screen rows for small boxes** (`desk_hold_begin_rows`): a hold whose commit fits a refresh of row
  presents takes no off-screen video memory and presents its commit as rows (fx-animhw measured the host-data
  upload into those rows at 40 ns a byte: 105 ms of the T23's CPU for a 656x477 open); a larger commit (a maximised
  window) keeps them and commits by engine copies. A restore's hold covers its path from the taskbar button and
  presents at the commit only what changed (`h->partial`, `h->changed`).
- While an image is drawn, nothing reads RAM as the screen (`direct_settling`: no scroll plan, no direct present),
  a window moved by engine copy across the image is composed as damage instead, the screen saver draws no image,
  and an opening motion whose hold ends early (a drag across it, the magnifier, a whole repaint) ends with it.
- Record: `[desktop] animate … duration_ms= sprite_px_max= cap= held_frames=` appended to the fields of
  sections 3, 9 and 10.

### 12.4 The desktop's rise out of LOGON's screen (item 1)

Lead decision (a): when the console goes from LOGON_UI to the session (activation after logon, unlock after a lock
the desktop asked for, the saver's password screen), the screen still shows LOGON_UI's last frame
(`grants_console_activate` paints nothing; the neutral black frame belongs to a concealment). The desktop's frame,
composed while concealed, is presented in strips that rise from the bottom over 216 ms (`DESK_REVEAL_NS`, the
logon's dissolve time; smoothstep: 13 strips of 13, 36, 55, 70, 80, 86, 88, 86, 80, 70, 55, 36 and 13 rows at
1024x768, the widest 90,600 pixels), one strip a refresh, the rows above it still LOGON's (`compositor.c
reveal_begin/reveal_end`). The desktop's first frame cost the same composition and present before, in one frame
(786,432 pixels: 34 ms at the T23's 43 ns composition alone); the reveal spreads it over 13 refreshes (the widest
strip 3.9-8.6 ms of composition at 43-95 ns a pixel, plus its present). Nothing reads the
screen meanwhile (`scanout_valid` stays 0, no engine move). The reverse (log off, lock, Shut Down) keeps the
session-end card continuity of section 11. Record: `[desktop] reveal frames= ms= frame_max_us= interval_max_us=
refused= screen=`; the self-test's `logon` kind fails `reveal_frames_low` (< 10) and `reveal_frame_slow` (a frame or
an interval of 20 ms or more). Host: `test_deskopen` reveal case, `[desktop] reveal frames=13 ms=200
interval_max_us=16666 refused=4 screen=800x600`: refused frames while concealed show nothing, every strip shows
LOGON's frame above and the desktop's scene below, `scanout_valid` stays 0 until the last strip; with animations
off (Safe Mode) the frame appears in one present. Arming: a LOGON session's first frames, a lock the desktop asked
for (Start > Lock, the saver's password): `logon.inc`; a Ctrl+Alt+Del return is not armed (the desktop cannot
tell it from a DOS full-screen session ending; it stays a cut).

### 12.5 Measurements (host T23 models, every frame checked against the software scene)

`tests/host/desktop/deskaccel_test.c` (`python3 -m unittest tests.host.desktop.test_deskaccel`, 4 tests OK). The
`t23` profile is the fx-deskaccel/fx-deskmotion model (composition 43.2 ns a pixel, rows 6.33 ns a byte); `t23hw`
is the fx-animhw calibration on trial upd12j (composition 95 ns, batch WRITE replay 32 ns a byte, host-data upload
40 ns a byte plus 30 us a band). Before = this lane's base (bands, HEAD f66a717ae) on the same rows where they exist.

`t23` (`DESKACCEL_ONLY=animations`): frames, span ms, worst frame ms (work), commit frame ms.

| motion | frames | span | worst frame | commit |
| --- | --- | --- | --- | --- |
| minimise 656x477 | 15 | 250.0 | 15.29 | 2.86 |
| restore 656x477 (from its button) | 15 | 230.5 | 14.51 | 14.24 |
| maximise 400x300 (cap 700) | 17 | 266.7 | 15.61 | 12.92 |
| restore from maximise 400x300 (cap 703) | 15 | 233.4 | 15.73 | 13.63 |
| open 656x477 | 16 | 236.4 | 14.49 | 12.65 |
| close 656x477 | 14 | 220.7 | 15.79 | 2.53 |
| sheet 360x200 (120 ms) | 9 | 133.3 | 5.62 | 3.29 |
| minimise while dragging 400x300 across it | 16 | 282.5 | 34.66 (work 22.17) | 4.53 |

`t23hw` (`DESKACCEL_ONLY=animhw`, the self-test's windows gate; the `[desktop] animate` record and the self-test's
verdict on it): before (bands) → after (window image).

| motion | before: frames / fps / frame_max_us | after: frames / fps / frame_max_us / extend_ms | self-test |
| --- | --- | --- | --- |
| open 656x477 | 13 / 63 / 12,280 | 16 / 61 / 14,498 / 33 | pass |
| close 656x477 | 14 / 61 / 15,539 | 15 / 62 / 15,789 / 16 | pass |
| minimise 656x477 | 14 / 59 / 13,653 | 17 / 59 / 15,822 / 50 | pass |
| restore 656x477 | 14 / 60 / 13,198 | 17 / 61 / 14,601 / 46 | pass |
| open 608x455 | 13 / 64 / 12,246 | 15 / 61 / 12,868 / 16 | pass |
| close 608x455 | 14 / 61 / 15,246 | 15 / 62 / 14,196 / 16 | pass |
| open 800x600 (reported) | 14 / 59 / 18,949 | 23 / 59 / 18,949 / 150 | pass (commit frame) |
| close, minimise 800x600 (reported) | 15 / 55 / 18,949; 18 / 57 / 13,454 | no image, hold only (see the record in 12.5a) | — |
| restore 800x600 (reported) | 17 / 56 / 18,949 | 25 / 59 / 20,902 / 183 | anim_frame_slow (commit frame) |
| maximise, restore from maximise 800x600 (reported) | 19 / 53 / 35,927; 20 / 55 / 30,504 | no image, hold only (see 12.5a) | — |

12.5a. The 800x600 rows without an image (`t23hw`, `cap=0`, the hold alone): close 6 frames in 200 ms, commit
19.0 ms; minimise 7 frames, commit 19.0 ms (the window goes in one frame once the 520,000 pixels behind it are
staged: before, the bands ran over it and the same commit followed); maximise 18 frames, commit 35.9 ms; restore
from maximise 18 frames, commit 30.5 ms (the maximised box's commit by engine copies: unchanged from fx-animhw).
The self-test judges such records on their frame time only (`cap=0`: `apps/areatest/model.c`).

Every frame of the self-test's windows stays within one refresh in both models (the strict asserts of
`animations()` and `animations_hw` hold). The waits (`extend_ms` 16-50) are refreshes in which the scene behind a
closing image or the off-screen slices of an opening one were not staged yet: the motion keeps 59-62 fps and
stretches by one to three refreshes instead of dropping a frame.

Host correctness (production desktop, fake display): `test_deskopen` (launched window, launch from the clicked
icon, About open/close with the shrinking image, placeholder, drag across a closing window, the reveal of 12.4),
`test_window_model` (every presenter, rows and 8 randomized sequences each identical to a full redraw),
`test_interaction` (goldens `maximize-outline`, `minimize-outline`, `restore-outline` re-recorded and reviewed:
the window's image instead of the bands), `test_deskurgent` (audit row `window_open_close_animation` re-recorded:
the scenario now minimises and restores a real window), `test_v3` (owned Win32 dialogs as sheets), `test_taskbar`.

### 12.6 Limits and decisions for the lead

- **Large windows on the T23 CPU path.** An 800x600 window's frame (480,000 pixels, 520,000 with its shadow) is
  above what one refresh can present on the T23 (about 650,000 pixels of row present with no other work), so its
  close, minimise and maximise draw no image (the hold alone: the window goes or appears in one frame once the
  scene is staged), and its open or restore ends with a commit frame of 19-21 ms (the window's first appearance;
  without animation that frame is the same). The hardware ways to scale without CPU uploads are the Savage's Streams Processor
  secondary stream (the overlay `src/savage_video.c` and `src/savage_streams.c` program for Xv: a hardware scaler
  of an image in video memory, with a colour-key/blend control) or its 3D engine (Mesa `savage`, textured
  quads). Either is a kernel display-driver feature (a new accelerator operation, ported from those sources per
  driver rule 3) and needs a directive.
- **Drag across a closing or minimising image.** Every motion of the drag is still its own frame and the dragged
  window is whole, but four frames carry 20-22 ms of work in the T23 model (the released part of the box composed
  live beside the image). Ending the image at the drag's start was measured worse (one 52 ms frame: the scene
  behind was not staged yet).
- **The image is drawn above every window** for its 120-200 ms (as the bands were): a closing window that was
  below another one is seen over it while it shrinks.
- **Maximise upscales** the old image with nearest sampling (title text is blocky for 200 ms); a filtered upscale
  costs a read of four pixels a drawn pixel.
- **Opening Files or Control Panel from the Start menu**: the image grows from the clicked row (32x32 box under
  the pointer) only when the program's first frame comes within 5 s of the click.
- Nothing of this has run on the trial machine: the T23 calibration of this section is the lead's run of
  `ciuki-areatest` (record fields `duration_ms`, `sprite_px_max`, `cap`, `held_frames`; checks `anim_frames_low`,
  `anim_fps_low`, `anim_frame_slow`).


## 13. Round 3 (fx-animfluid, lead decisions of 2026-11-21 17:29)

### 13.1 The logon's first transition on the trial machine (item 0)

Evidence (T23 upd12m bc230d58, boot 52, private netlog read in place): `[logon] transition kind=show
from=console to=loading/list frames=2 ms=172 frame_max_us=172000 cost_max_us=111000 damage_px_max=15048
first_us=755001`; the first frame's own record `[logon-ui] frame mode=loading ... static_us=245000 diff_us=109000
compose_us=139000 present_us=482001 damage_px=786432 mhz=1004`; `[cpu] task=logon-ui#44 class=2 base=7`.

What the real first frame does: nothing unusual. It is one whole-screen frame (786,432 pixels at 1024x768) and
every stage of it ran 20-25 times slower than the counted-work model of `logon_latency_test.c` (composition 177 ns
a pixel against 7, the present 482 ms for 3 MB against about 20 ms). The cause is the scheduler, not the work:
LOGON_UI ran at level 7 while the session it shows "Please wait" for starts beside it (the desktop's compositor in
the compositor class, level 9, and its workers; the boot probes at 9-10). A level-7 task behind a busy level-9 one
runs only when the kernel's starvation boost lifts it, after 100 ms in the ready queue (`task.c`
`task_ready_timer`): the 15,048-pixel frame took 111 ms and the next one came 172 ms after the first. And the
dissolve's clock started at the first frame's bind, before its 755 ms present, so the whole 216 ms dissolve had
elapsed when the second frame was built: frames=2.

Fixes:
- LOGON_UI runs in the high class (P_HIGH, level 13: `supervisor.c`, spawn of `CIUKI_SECURITY_ROLE_LOGON_UI`),
  the base Windows gives a HIGH_PRIORITY_CLASS thread at normal priority (Microsoft Learn, "Scheduling
  Priorities", <https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities>: base 13), the
  class SetPriorityClass names for a UI that "must respond quickly when called by the user, regardless of the load"
  (<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setpriorityclass>,
  the Task List example). LOGON_UI is one thread, sleeps between its 60 Hz frames and polls every 20 ms while
  hidden (5 per mille of the CPU on an idle desktop, boot 52 `[cpu] top=... logon-ui#44:5k`).
- A SHOW's dissolve clock starts when its first frame is on the screen (`frame.c` `lui_frame_presented`), not at
  its bind.
- A late frame advances a dissolve by at most two periods (`LUI_MOTION_CATCHUP_US`): under load the dissolve slows
  down (at least 8 frames) instead of jumping to its end.

Host evidence: `scheduler_priorities_test.c` `logon_ui_class_test` (production scheduler): beside a CPU-bound
compositor at 9, a 60 Hz task at 7 waits 100 ms for each turn (4 frames in 2 s), at 13 0 ms (118 frames).
`logon_motion_test.c` "T23 session start" replays the boot-52 hand-off through the production loop with the
counted-work model plus that scheduling: at level 7 the first frame takes 546 ms and a dissolve frame 102 ms
(trial: 755 ms, 111 ms), and the pre-round-3 clock gives frames=2 as on the machine; at level 13 the first frame
takes 46.5 ms and the dissolve has 15 frames, the largest interval 18.5 ms (self-test thresholds: 12 frames,
20 ms).

### 13.2 Large windows (decision 1): what one refresh can carry on the T23

Rates (T23): the kernel's row present 6.33 ns a byte (25.3 ns a pixel; the host model's 7.46, 29.8 ns), a RAM copy
of a staged pixel 13.4 ns (8 bytes at 1.67 ns), the window image 40 ns a drawn pixel (`DESK_SPRITE_RATE_PS`:
nearest sampling plus its row present), an engine copy 10 ns a pixel plus 2 us a request, CIUKI_ACCEL_WRITE into
off-screen rows (BCI host data, one uncached MMIO store a pixel) 40 ns a byte plus 30 us a 4 KiB band (189 ns a
pixel), composition 95 ns a pixel (fx-animhw calibration). Frame budget for the image work: 15/16 of a refresh,
15.6 ms.

A close or minimise must put the window's whole box on the screen in its first moving frame: every pixel of it is
either the scaled image or the scene the image uncovers. Per-frame floors for the first frame (box = the outer box
with the shadow; 800x600: 816x616 = 502,656 pixels; maximised: 1024x736 = 753,664):

| path | per box pixel | 800x600 first frame | maximised first frame |
| --- | --- | --- | --- |
| CPU (round 2): staged scene copied to RAM, rows | 38.7 ns | 19.5 ms floor (no image yet): does not fit | 29.2 ms: does not fit |
| scene in off-screen VRAM, ring by BCI copy, RAM kept equal to the screen | 23.4 ns ring, +16.6 ns an image pixel | fits with the image at 229,000 px (2/3 scale) | 17.6 ms floor: does not fit |
| scene in off-screen VRAM, ring by marked BCI copies, RAM synchronised at the commit | 40 ns an image pixel only | fits with the image at 390,000 px (0.88 scale) | fits at 390,000 px (0.72 scale) |

Staging the scene behind before it is uncovered: composition 95 ns a pixel in every case, plus the upload into
off-screen rows: 189 ns a pixel through BCI host data today (800x600: 143 ms; maximised: 214 ms), 25 ns a pixel
through a CPU write-combined copy (EXA's own CPU access: `savage_exa.c` line 120 sets EXA's `memoryBase` to the
linear aperture, and EXA reads and writes off-screen pixmaps with the CPU wherever the driver has no hook, e.g.
`DownloadFromScreen` is `#if 0` at line 181): 800x600 60 ms, maximised 90 ms. The off-screen rows beside the
locked wallpaper are 512 at 1024x768x32 (fx-animhw): a 616-row box does not fit without lending the wallpaper's
rows (which hold most of the scene behind a maximised window already).

Conclusion: with the kernel of this tree no path gives an 800x600 close a moving image within a refresh. The
round-2 CPU path is bounded by the row present of the whole box; restoring the ring by BCI copies only pays when
the staging upload is a write-combined CPU copy and the RAM frame is synchronised at the commit instead of every
frame. Both are outside this directive:
- **Kernel: CPU write-combined access to the desktop's off-screen rows** (the Savage platform maps only the
  scanout and the cursor page for the CPU, `platform.c` line 127: "Every actual CPU access uses the checked
  platform_fb_write/lfb service"; `fbdev_accel_write_epoch` refuses off-screen bands without the engine). A new
  checked service: a write-combined alias of the rows the desktop's off-screen manager granted it, written after
  `savage_ddx_sync` (EXA's `exaWaitSync` before CPU access), never the 3D heap's or another process's rows.
- **Compositor: a VRAM sprite hold** (`desk_hold_begin_sprite` keeps `hold_vram` rows for a box above the image
  budget, `stage_region` uploads what it stages, the uncovered ring is presented as marked BCI copies from those
  rows through the kernel's COPY, which runs xf86-video-savage's `SavagePrepareCopy`/`SavageCopy`, `savage_exa.c`
  lines 351-427, and RAM inside the box is synchronised from `next` at the commit; `direct_settling` already keeps
  RAM from being read as the screen inside a sprite hold).
Recommended: one directive for both (the kernel service first, its contract reviewed), then the compositor part.
Until then an 800x600 close or minimise keeps round 2's behaviour (the window stays until the scene behind it is
staged, then goes in one frame, `cap=0`), now with its commit as rows (13.3).

### 13.3 What changed in this round for large windows

- **Commits as rows.** The rows of a hold's commit that the off-screen rows do not hold, and every piece of its box
  that is not a clean video-memory row, go to the screen as the kernel's row present (`compositor.c`
  `present_rows`, `present_rows_in`, used by `present_hold`) instead of batch WRITE records the Savage's kernel
  replays on the CPU (32 ns a byte against 6.33). Figures: 13.5.
- **Filtered upscaling.** An image drawn larger than its snapshot (maximise; a restore from maximise) is bilinear
  (pixel centres, edges clamped, 8-bit weights: a vertical pass over the snapshot's width a row, then two taps a
  pixel; `sprite_paint_bilinear`), never nearest. Its cost is measured by the same smoothed sprite rate that caps
  the motion, so on a slow machine a shorter part of the path is drawn, not a slower frame. Nearest sampling remains
  for downscaling (the reduced snapshot below half size) and as the fallback when the row buffer cannot be
  allocated.

### 13.4 A 3D-engine path for maximised windows (design, for its own directive)

Implemented by fx-anim3d (section 16), with the changes the T23's memory and
Mesa's texture limits required: strip textures in a grid, the scene behind
from RAM as rows (not a BCI copy of it), the front plane copied by the kernel.

A maximised 1024x768 window cannot move within a refresh on any 2D path above unless its scene is staged in video
memory first (90-214 ms before the first frame). A GL compositor moves it with the 3D engine instead:
- The window's image becomes a texture once, at the start: Savage textures are power-of-two up to 2048x2048 (Mesa
  7.11.2 `savage_xmesa.c` lines 428-438, `driCalculateMaxTextureLevels(..., 11 /* max 2D texture size is
  2048x2048 */ ...)`), so a 1024x736 image is a 1024x1024 texture (4 MB at 32 bpp, 2 MB at 16 bpp) in the
  off-screen heap the 3D probe already qualifies (`[3d] probe phase=preflight ... free_vram=12382208`), uploaded
  once (19 ms at the write-combined rate, or by AGP).
- Each frame: the scene behind the window from a copy of the screen taken before the change (the screen itself
  is the scene behind except under the window, so one BCI copy of the box into off-screen rows at the start and
  the window drawn alone into the texture), then one textured quad at the frame's place and size, its alpha in
  the vertex colour (modulate) for the fade; the CPU only writes a few command words. Through the ported Linux
  savage DRM command stream (`savage_drm.h` `SAVAGE_CMD_STATE`, `SAVAGE_CMD_DMA_PRIM`/`SAVAGE_CMD_VB_PRIM`) and
  the Mesa savage state of `savage3d.c`, rendering into the front buffer under the desktop's lease.
- Fill cost: the quad covers at most the window (753,664 pixels); the Savage's textured fill rate is the engine's
  business, the CPU waits only for the marker before its next access.
This is a kernel display feature (a desktop-owned 3D context beside the GL programs' leases) and needs its own
contract (driver rules 2-3: the sequences from Mesa `savage` and Linux `savage_state.c`).

### 13.5 Measurements (host T23 model `t23hw`, `DESKACCEL_ONLY=animhw`, every frame checked against the software scene)

Before = round 2 (81797d53d); after = this round. frames / fps / frame_max_us / commit_us.

| motion | before | after |
| --- | --- | --- |
| self-test windows (656x477, 608x455: open, close, minimise, restore) | 15-17 / 61-67 / 12,868-15,826 | unchanged |
| open 800x600 | 23 / 59 / 18,949 / 18,949 | 23 / 61 / 15,280 / 8,525 (target met) |
| restore 800x600 (from its button) | 25 / 59 / 20,902 / 20,902 | 25 / 60 / 18,358 / 9,751 (an image frame of 18.4 ms remains; self-test pass) |
| maximise 800x600 | 18 / 56 / 35,927 / 35,927 | 18 / 60 / 13,482 / 13,482 (target met) |
| restore from maximise | 18 / 57 / 30,504 / 30,504 | 18 / 60 / 13,482 / 13,482 (target met) |
| close, minimise 800x600 | 6-7 / 27-31 / 19,000 (no image, `cap=0`) | unchanged (13.2) |

The maximise rows draw the part of the path whose image fits (`cap`), now filtered; the commit is the frame that
puts the window at its new size on the screen.

`t23` profile (`DESKACCEL_ONLY=animations`), maximise 400x300: before 17 frames, 266.7 ms, worst frame 15.61 ms;
after 19 frames, 300.0 ms, worst frame 14.27 ms. The filtered image is priced at its own rate
(`DESK_SPRITE_FILTER_RATE_PS`, 72 ns a pixel until measured; learned apart from the plain rate) in the motion's cap
(`client.c animation_cap`) and in the staging budgets beside it (`sprite_frame_rate_ps` in `hold_fit` and
`sprite_fit`): every frame stays within a refresh, and the window at its new size waits two more refreshes at the
end for its slices (the test's bound for this row is 20 frames and 320 ms). The alternative, nearest sampling, keeps
17 frames with blocky text: filtered was chosen because it fits every frame.

## 14. Round 4: large windows carried by the 2D engine (fx-animfluid, lead decisions of 2026-11-21 21:41)

Lead decision 1: an 800x600-and-larger close or minimise moves the window's image (the owner's
complaint was exactly the window that "non si smaterializza seguendo l'animazione"), with the
write-combined off-screen memory of 13.2 and the scene behind kept in video memory and restored by
the BCI BitBlt. Decision 2 (maximised windows through the 3D engine, 13.4) is the lead's own
directive; decision 3 keeps the bilinear maximise.

### 14.1 Kernel: write-combined off-screen rows

`docs/design/framebuffer-write-combining.md`, amendment of this round (sources, decision, records).
In short: the Savage owner grows the framebuffer's MTRR WC range over its off-screen lease (rows
768-2047 at 1024x768x32: one 8 MiB pair; on the trial machine rows 1024-2047 were UC), maps a
kernel-only WC alias of those rows while it holds the lease, and fbdev writes a
`CIUKI_ACCEL_WRITE` band into them with the CPU after the engine is idle (EXA's `exaMemcpyBox` after
`exaWaitSync`), draining the WC buffers before the engine may copy them. `CIUKI_ACCEL_QUERY`
answers `CIUKI_ACCEL_CAP_OFFSCREEN_WC` (8). Cost on the T23: the row present's 6.33 ns a byte for
the copy, plus the band's copy into the staging page and its presenter call, against 40 ns a byte
plus 30 us a band of host data: 13.2's "25 ns a pixel".

### 14.2 Compositor: the ring hold

A close or minimise whose box (with the shadow) is above the image's frame budget
(`desk_sprite_budget_px`) on a kernel with `CIUKI_ACCEL_CAP_OFFSCREEN_WC` keeps the hold's
off-screen rows (`hold_vram`: in steps of 16 rows; 509 of the 616 an 800x600 box needs beside the
locked wallpaper's 768) and becomes a **ring hold** (`desk_hold_begin_sprite`, `h->ring`):
- **Staging.** Every slice of the scene behind (`stage_region`, `hold_stage`) is uploaded to those
  rows as it is staged (`hold_upload`: one WRITE, a write-combined copy in the kernel). The staging
  rate is learned apart (`ring_stage_learned_ps`; 130 ns a pixel until measured: composition 95 plus
  the copy and its bands).
- **What the image uncovers.** At the end of the frame step (`sprite_hold_frame`), after its
  uploads (a WRITE waits for queued copies), the region the image uncovers this frame that is staged
  and inside those rows, less the image's new box, a part a drag released and the software pointer
  (`ring_region`), goes to the screen at once as EXA-marked engine copies from the rows
  (`ring_queue_early`: `CIUKI_ACCEL_COPY_MARK`, xf86-video-savage `SavagePrepareCopy`/`SavageCopy`
  through the kernel's copy, `savage_exa.c` lines 351-427). The engine copies while the CPU gives
  the RAM frame the same pixels from the staged scene (`scene_inner`) and draws the image; the frame
  waits for the marker before its first CPU access to the screen (`marker_wait`), as
  `hold_commit_early`. Without markers the same copies go with the frame's present.
- **The rest of the box** (`present_ring`): the image's box through `present_sprite` (its measured
  rate); the rows below the off-screen rows, under the pointer or staged late as the kernel's row
  present, never CPU-replayed WRITE records (they were 13 ms of the first frame in the T23 model).
- **RAM is kept equal to the screen** inside the box (the fade blends over it); nothing reads RAM as
  the screen meanwhile (`direct_settling`).
- **The cap** (`client.c animation_cap`, `desk_ring_first_px`). The first moving frame shows every
  pixel of the box anew: the image at the image's rate, the rest of the off-screen rows at
  `DESK_RING_PS` (16 ns: the RAM copy of a staged pixel, 13.4 ns on the T23, plus a share of the
  copy request; the engine's 10 ns a pixel overlaps), the rows below at the image's rate. The motion
  starts at the largest image for which that fits `DESK_SPRITE_FRAME_NS` and shrinks from there over
  the whole duration (smoothstep, the fade over the second half): on the T23 model an 800x600 close
  starts at 0.56 of the frame's size (`cap=559`). The hold commits as before; its commit's rows come
  from video memory where they are clean (`present_hold`).
- **Without an image** (`desk_hold_plain`: no size fits, e.g. a maximised 1024x736 box, whose 232
  rows below the off-screen rows alone take 9.5 ms) the hold keeps its rows: its slices are
  uploaded and its commit is engine copies (section 9), no longer row presents.
- Record: `[desktop] animate ... image= ring_px_max= ring_rows=` (`image=1` when the window's image
  moved; `ring_px_max` the largest part of a box one frame showed by engine copies; `ring_rows` the
  off-screen rows of a ring hold). Self-test: `anim_ring_no_image` (a ring hold that drew no image),
  figure `anim_ring_px` (`docs/design/area-selftest.md`).

### 14.3 Measurements (host T23 model `t23hw`, every frame checked against the software scene)

`tests/host/desktop/deskaccel_test.c`: the fake kernel answers `CIUKI_ACCEL_CAP_OFFSCREEN_WC` and
prices an off-screen WRITE as the CPU copy (staging copy at the RAM rate, the copy at the row
present's rate, 4 us a band, no engine) when `offscreen_wc` is set (`DESKACCEL_WC=0` models the
kernel before this round). The strict gate runs the round-3 rows and then the same rows with the
write-combined kernel (`animhw-wc`), where the 800x600 close and minimise are gated: every frame
within a refresh, at least 12 frames, `image=1`.

frames / fps / frame_max_us (commit_us); before = round 3 (13.5), after = this round's kernel.

| motion | before (round 3) | after (write-combined off-screen rows) |
| --- | --- | --- |
| close 800x600 | 6 / 27-31 / 19,000, no image (`cap=0`) | 17 / 65 / 13,472 (3,662), image from 0.56 scale (`cap=559`), ring 262,164 px, 509 rows |
| minimise 800x600 | 7 / 31 / 19,000, no image | 21 / 62 / 12,303 (4,791), image from 0.57 (`cap=566`), ring 339,030 px |
| open 800x600 | 23 / 61 / 15,280 (8,525) | 17 / 61 / 15,141 (8,525) |
| restore 800x600 (from its button) | 25 / 60 / 18,358 (9,751) | 18 / 62 / 15,871 (9,735): target met |
| maximise, restore from maximise 800x600 | 18 / 60 / 13,482 | 9 / 61 / 13,482: the hold's slices upload in 120 ms, no longer 300 |
| self-test windows (656x477, 608x455) | 15-17 / 61-67 / 12,868-15,826 | unchanged (their boxes fit the CPU path: no ring) |

The first moving frame of the 800x600 close (13.5 ms in the model) is the sprite's scaling and row
present (150,000 pixels), the RAM copy of the 352,000 pixels it uncovers and the rows below the
off-screen rows; the engine's 262,000 copied pixels overlap it. The model counts a RAM copy at
4 bytes a pixel (1.67 ns a byte); the T23 reads and writes 8: about 2.4 ms more for that frame on
the machine, still within a refresh. The cap is computed with the 13.4 ns figure, so the machine's
first frame stays within its budget.

### 14.4 Limits

- **The first moving frame shows the image at 0.56-0.57 of the window's size**, not 0.98: a
  visible step at the start of a large close or minimise (the CPU must present the image and the
  rows below the off-screen rows in that frame). More off-screen rows would raise it (the locked
  wallpaper holds 768 of the 1280); the 3D path of 13.4 removes it.
- **Maximised windows** (1024x736) still change without a moving image (`image=0`, no ring cap
  fits): lead decision 2, its own directive (13.4).
- **Adapters without the write-combined off-screen path** (VESA, other 2D drivers, a refused MTRR
  plan) keep round 3's behaviour (`cap=0` for boxes above the budget).
- Nothing of this has run on the trial machine; the lead's checks are in the report
  (`build/codex/animfluid-report.md`).

## 15. Round 5: the reveal and the open commits on the trial machine (fx-animfluid, lead decisions of 2026-11-22 02:44)

### 15.1 What each reveal frame did on the machine (trial boots 57 and 59, round-2 code)

Records (private netlogs, read in place): `[desktop] reveal frames=3 ms=249 frame_max_us=137000
interval_max_us=144000 refused=0` (boot 57; boot 59: `ms=257 frame_max_us=137000 interval_max_us=147000`),
`[security] console restored ms=138` (the kernel: LOGON's activation to the session's first present),
`[desktop] session first-frame ms=3043 concealed=1` printed just before the reveal record, and
`[display] refresh period_us=16670 source=retrace` between the two.

What the code did, read against those records:

- **The first frame was not ready under LOGON's screen.** A concealed session's frames stop at
  `desk_pointer_sync` (`compositor.c`): the kernel suspends the input grant of a hidden console, so the
  pointer query answers EBUSY (`grants.c` `grant_domain`) and the frame returns before composing anything.
  `refused=0` in both records confirms it: no frame ever reached `reveal_end` while concealed (the
  `session first-frame ... concealed=1` record is the first frame *after* the activation; "concealed=1"
  only says the session is a LOGON one). So the first strip was the desktop's first composition ever:
  `desk_shell_background` builds its background cache for the whole screen at the first scene call
  (3 MB wallpaper copy plus every desktop icon and label drawn), the render cache is allocated, glyph and
  icon caches are filled and the frame's pages are touched for the first time. The activation's RESYNC
  (`input.c`) and the pointer resync also threw the RAM frame away (`frame_valid=0`).
- **The refresh was timed inside the reveal.** `desk_accel_offscreen_reset` (the first frame of a display
  generation) asks `CIUKI_ACCEL_REFRESH`; without a CRTC rate the kernel times two retrace starts with the
  engine's wait, holding the presenter (`fbdev.c` `refresh_query`): up to two refreshes.
- **Engine activation damage after the strip cut.** `reveal_begin` ran before the frame's accel block, whose
  `desk_accel_reset` (engine caps changed) damages the whole screen: that damage was not cut to the strip.
- With the first frame at 137 ms, the reveal's smoothstep clock (time based) was near its end at the second
  frame: three frames in all.
- **After a lock the reveal never ran.** `desk_reveal_arm` sets `armed=2` and only `reveal_end` turned it
  into 1; refused syncs never reach `reveal_end`, so after an unlock the reveal was disarmed (or expired
  after 5 s).

The host models could not show it: `deskopen_test.c` refused the *present* (after the composition), and the
cost models price composed pixels (`scene_px`), not the whole-screen caches built outside them.

### 15.2 What changed

- `desk_reveal_concealed` (`compositor.c`), called when `desk_pointer_sync` answers EBUSY: arms the reveal
  (LOGON session: `armed=-1` → 1; lock: 2 → 1), counts `refused`, and composes the frame's damage into the
  RAM frame (the kernel allows a concealed session's queries, `grant_query_check`; composing touches no
  display). The composed damage becomes present damage; `reveal.precomposed` says the RAM frame is the
  scene. Not while a motion or hold runs (their frames do that), nor for a system scene (LOGON_UI).
- `desk_reveal_presentable`: after a precompose the RESYNC (`input.c`), the pointer resync and
  `desk_accel_reset` add whole-screen *present* damage instead of composition damage; the RAM frame stays.
- `reveal_begin` now runs after the accel block and cuts present damage too (`withheld_present`); the
  software pointer's present above the strip waits for its strip (`reveal_clip`): there LOGON's last frame,
  with its own pointer, is still on the screen.
- The refresh timing is deferred over the reveal (`accel_backend.c` `timing_deferred`) and learned when it
  ends (`desk_accel_timing_due`).
- Since the readiness message to LOGON follows the first refused frame (`desktop.c`), "session ready" now
  means what `logon_session.c` states: the first frame is composed. The composition moved from the first
  reveal frame to LOGON's "Please wait" screen (LOGON_UI runs in the high class since round 3, so its
  frames are not starved by it).
- Record: `[desktop] reveal ... precomposed_px= precompose_ms=` (what the concealed frames composed).

### 15.3 Window opens: the commits of boot 57 and the corrected model

**The model correction.** Five copies of the compositor counted 4 bytes a pixel in `copy_bytes` (the
staged scene into the RAM frame in `scene()`, the hold commits, `ram_copy`), while the window image's copies
counted 8 (read and write) or 12 (blended). The T23's RAM copy is 13.4 ns a pixel: 8 bytes at 1.67 ns
(section 13.2), so the `t23hw` model priced those copies at half. `DESK_COPY_BYTES_PX` (8) is now the unit
everywhere; `copy_bytes` means bytes read plus bytes written.

With the corrected model (`DESKACCEL_ONLY=animhw`, write-combined kernel), the round-4 code missed one gated
row: the 656x477 restore's commit, 17.2 ms. Its partial hold (the path from the taskbar button) copied the
whole box from `next` into the RAM frame (486,000 pixels, 6.5 ms) although the RAM frame there already holds
the frozen image, which is the scene after it outside the changed boxes. `hold_commit` now copies only what
the commit presents (the changed boxes, the damage and the image's last place): 16.1 ms.

**What the machine's commits did (boot 57, round 2).** Opens reached `extend_ms` 198-248 and committed in
75-111 ms. Round 2 staged its slices at the kernel's BCI host-data upload (40 ns a byte: 160 ns a pixel)
plus the 95 ns composition, the 255-260 ns a pixel that `DESK_HOLD_RATE_PS` guesses before measuring; at the
250 ms bound the commit composed and uploaded the rest of the box in one frame: 75-111 ms is 290,000-435,000
pixels at that rate, most of a 640x480-class window. The corrected model shows why the bound is reached at
all: during the motion the image's drawing fills the frame and the slices are tiny (624-816 pixels a frame
in the 656x477 and 800x600 opens); the staging happens in the extension, 85,000-131,000 pixels a refresh
(the image is still, at full size). On the round-4 kernel the upload is a write-combined CPU copy (about
38 ns a pixel with its RAM copy), so a pixel stages in about 133 ns instead of 255.

**Decision on the 250 ms bound: kept.** Corrected-model extensions: 16-50 ms (the self-test's windows),
50-66 ms (800x600 open and restore), 133 ms (800x600 minimise, the ring hold). A maximised box (753,664
pixels) stages in about 100 ms at 133 ns, about 8 refreshes of extension slices, about 135 ms. 250 ms is
about 1.9 times that worst case, the margin boot 57 showed between the model and the machine. A shorter
bound puts the remainder back into one commit frame (the 75-111 ms frames of boot 57); a longer one keeps a
still image on a machine that cannot keep up. What is waited for is the window's own full-size image, and
the first-frame record now ends at the motion's first frame (15.4), so the extension is in neither the
window's launch figures nor a moving frame.

| motion (T23 model `t23hw`, WC kernel) | round 4 as reported | round 4, corrected copies | round 5 |
| --- | --- | --- | --- |
| open 656x477 | ≤15,826 us | 14,939 | 14,939 |
| close 656x477 | ≤15,826 | 16,014 | 16,014 |
| minimise 656x477 | ≤15,826 | 16,008 | 16,008 |
| restore 656x477 | ≤15,826 | **17,220** (commit) | 16,114 |
| open / close 608x455 | ≤15,826 | 13,324 / 14,351 | 13,324 / 14,351 |
| open 800x600 | 15,141 | 15,942 | 15,942 |
| close 800x600 | 13,472 | 16,048 | 16,084 |
| minimise 800x600 | 12,303 | 14,211 | 14,509 |
| restore 800x600 | 15,871 | 15,980 | 15,980 |
| maximise / restore from maximise (reported) | 13,482 | 16,748 | 16,320 |

**The maximise commit.** With the corrected copies it was 16.75-16.77 ms (both the `t23hw` row and the
gated 400x300 maximise of the `deskmotion` profile, `test_deskaccel`): a 739,000-pixel RAM copy of `next`
(5,776 KiB at 1.67 ns a byte, 9.9 ms) plus the CPU present of the rows the hold could not keep in video
memory (896 KiB at 7.46 ns, 6.8 ms), the engine copying the other rows meanwhile (EXA markers). The hold
took its rows in steps of 16 (`hold_vram`): 498 of the 512 rows beside the locked wallpaper. It now takes
the largest fit (a binary search over the 15 rows above the first fit): 512 rows, 14 fewer CPU-presented
rows, 0.43 ms less. Maximise and its restore: 16,320 us, under a refresh in both profiles. The rest of the
commit is what one frame must do in this design (RAM made the scene, the rows outside video memory
presented by the CPU); the 3D path (13.4, lane fx-anim3d) replaces it for maximised windows. The rows the
largest fit adds also change two 800x600 rows a little (close 16,048 -> 16,084 us, minimise 14,211 ->
14,509 us: more rows uploaded during the slices), both under a refresh.

### 15.4 First-frame records end at the motion's first frame

A launched window whose open motion draws its own image (the sprite taken from its first content) is on the
screen from that frame: `launch_frame_pending` ends there (`compositor.c`), so `[desktop] first-frame`
(`present_ms`, `total_ms`), the launch mark and `[desktop] first-show` (new field `image=1`, `zoom=0`) stop
there, not after the ~200 ms motion. Windows that appear without an image keep the old rule (the frame
without a hold over them).

### 15.5 Measurements (host)

- `deskaccel_test.c` `reveal_hw` (`DESKACCEL_ONLY=reveal`, T23 profile `t23hw`, a cold LOGON session
  desktop at 1024x768 with the engine): 10 frames refused while concealed composed 786,432 pixels (74.7 ms
  of modelled work under LOGON's screen); after the RESYNC 13 strips over 202 ms, the first 0.42 ms, the
  largest 11.53 ms (the widest strip's rows through the batch presenter), 0 pixels composed after the
  activation; the final scanout equals the software scene. Record:
  `[desktop] reveal frames=13 ms=202 frame_max_us=11509 interval_max_us=17413 refused=10 screen=1024x768
  precomposed_px=786432 precompose_ms=74`.
- `deskopen_test.c` `reveal_concealed`: the same at 800x600 through the fake display (refusal at the pointer
  sync, the RESYNC through `desk_input`): 13 strips, rows above the strip still LOGON's, each row presented
  once, nothing composed after the activation but the pointer; after an unlock the reveal runs too; with
  animations off one frame.

## 16. Large closes and minimises through the 3D engine (fx-anim3d, 2026-11-22)

Directive `docs/directives/fx-anim3d.md`. A maximised 1024x736 window could not move within a refresh on
any 2D path (sections 13.2, 14.4: its close and minimise drew no image, `image=0`); round 4 moved an 800x600
window from 0.56 of its size. Evidence: `docs/validation/fx-anim3d.md`.

### 16.1 Sources (researched 2026-11-22)

- Mesa 7.11.2 (`third_party/mesa-7.11.2`), the complete savage DRI driver: `savagetex.c` `tileInfo_pro`
  (lines 67-73: SuperSavage textures in 2 KiB tiles of 32x16 texels, 4x2 subtiles of 8x8) and
  `savageUploadTexLevel` (233-345); `savage_xmesa.c` 428-438 `driCalculateMaxTextureLevels(..., 4, 11, ...,
  12, GL_FALSE, 0)` with `dri/common/texmem.c` 975-1035: the largest texture is the one whose full mip chain
  fits *every* texture unit (two on the Savage4 family) in the card heap, so the 4.28 MiB heap of a
  1024x768x32/Z16 client allows 512 texels, not 1024; `savageioctl.c` 542-631 `savageFlushCmdBufLocked` (one
  command buffer, the drawable's cliprects) and 440-474 `savageSwapBuffers`; `savagestate.c` 639-670
  `savageDDDrawBuffer` (GL_FRONT renders into the front plane) and 697-699 with `savagecontext.h` 318-319
  (`SUBPIXEL_X -0.5`, `SUBPIXEL_Y -0.375`: the hardware coordinates the replay test checks); `main/texstore.c`
  `_mesa_texstore_argb8888` (GL_BGRA bytes into an RGB texture: the swizzle path, alpha one);
  `savageioctl.c` 653-661 `savageDDFinish` with `savageioctl.h` 44-49 `WAIT_IDLE_EMPTY` (glFinish flushes the
  command buffer, emits a BCI event waiting for the 2D and 3D engines and waits for it: the calibration's
  completion, 16.2).
- Linux v6.1 `drivers/gpu/drm/savage` (`third_party/linux-savage-drm`): `savage_state.c` 877-923
  `savage_dispatch_swap` (one ROP 0xCC BCI copy per box to the screen), the verifier CiukiOS runs for every
  command buffer (`s3savage/mesa_drm.c`); `savage_bci.c` 586-631 `savage_driver_firstopen` (Linux maps the
  frame buffer write-combined for these uploads: see 16.6); `savage_bci.c` 944-988 `savage_bci_event_emit`/
  `savage_bci_event_wait` (the event glFinish waits for, verified by `s3savage/mesa_drm.c`).
- X.Org 1.7.7 DRI1 (`hw/xfree86/dri/dri.c` `DRIClipNotify`): the window system owns the front buffer and the
  cliprects, the DRI client renders and swaps into them (`gl-window-regions.md`).
- xf86-video-savage 2.3.9 `src/savage_exa.c` 174, "Composite not implemented yet": the chip's 2D engine has
  no stretch (section 12.1); scaling is the 3D engine's.
- Microsoft Windows 98 Resource Kit, chapter 12 "Overview of Multimedia" (`build/rskt/wrkc12_1.htm` of the main
  checkout): DirectDraw "supports accelerated animation techniques by providing direct access to bitmaps in
  off-screen display memory as well as extremely fast access to the blitting and buffer-flipping capabilities"
  and Direct3D "supports the 3D-rendering functionality built into modern display adapters": the image as
  off-screen surfaces drawn by the adapter's 3D engine and blitted to the screen is Windows 98's own model.
- AnandTech, "S3 SuperSavage MX/IX Mobile 3D Accelerator" (<https://www.anandtech.com/show/736/4>,
  <https://www.anandtech.com/show/736/6>): SuperSavage IX core and memory at 143 MHz (SDR), one pixel a clock
  with two textures: the 7 ns a pixel the model takes for the textured fill (16.3).

### 16.2 Design

- **Who draws.** The desktop owns the screen as an X server owns the DRI1 front buffer. Its own DRM client
  (`CIUKI_DRM_DESKTOP_TOKEN`, abi.h) is opened only for a motion and closed as soon as the image fades. The
  kernel authorises it while the caller is the supervisor desktop with a presentable display grant of this
  framebuffer generation (`core/display_drawable.c display_desktop_drm_live`); a game's lease suspends the
  grant, so the client is no longer live and the display worker reaps it. OPEN takes the screen's size
  (1024x768x32 with Z16: front, back and depth planes of 3+3+1.5 MiB and a 4.28 MiB card texture heap);
  no AGP heap (no durable attempt marker, no 16 MiB allocation per motion, no texture reads over AGP 1x).
  The heap is not zero-filled for this client (round 1; round 2 zero-fills it, 16.7) (12 MiB of 2D fills,
  about 15 ms, would be a frame of the desktop), and READ is refused for it, so nothing a previous client left can reach it; it shows only boxes
  it drew whole in the same frame. QUERY with the desktop token answers EBUSY while another client or a
  hardware render3d context has the device; any other process's OPEN, and a hardware context, closes the
  desktop's client first (`drm.c drm_yield_desktop`, record `[3d] desktop yield`): the game's lease rules are
  unchanged and it never waits for an animation.
- **What the 3D engine draws.** `sdk/mesa/compositor.c` makes ordinary GL calls on the complete Mesa savage
  driver: the window image (the frame's on-screen part) as 512x64 strip textures in a grid (each 128 KiB:
  one kernel transfer; the first and last texel rows repeat the neighbouring strips' rows so bilinear filtering
  is continuous across row seams; a column seam at x=512 clamps on both sides), `GL_RGB` from the desktop's
  BGRA bytes (alpha one), `GL_LINEAR`, `GL_CLAMP_TO_EDGE`, `GL_MODULATE`; each refresh one textured quad a
  strip, at the image's place in screen coordinates (`glOrtho(0,W,H,0)`), into the private front plane
  (`glDrawBuffer(GL_FRONT)`), opaque (blending `GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA` when the alpha is below
  one, which the desktop does not use: 16.2, fade). Mesa tiles the texels, emits the state and vertices, and
  the pinned verifier checks every command buffer. Then `CIUKI_DRM_PRESENT_BOXES` (abi.h 11) copies the
  front plane's box to the screen (the kernel's `present_window` route: `savage3d_mesa_present_window`, the
  EXA copy per box Linux `savage_dispatch_swap` emits) and returns when the copy completed.
- **What the CPU does.** Everything else stays round 2's sprite hold: the scene behind the window is
  composed off screen (`next`, staged in slices), what the image uncovers is presented from RAM - now as the
  kernel's row present (6.33 ns a byte) inside and around the motion, never CPU-replayed WRITE records (32 ns
  a byte); the image's own box is never presented from RAM (`compositor.c present_box`) and never painted into
  it (`sprite_paint`) while the 3D engine draws it. The hold keeps no off-screen rows: while the device is
  open they are the 3D heap (`savage2d_cache_transfer`), and they come back with a new cache epoch.
- **When.** A close or minimise whose hold box is larger than the CPU image budget
  (`desk_sprite_budget_px`), with the hardware pointer, on an adapter whose QUERY offers the layout and whose
  card heap holds the strips, once this session's 3D rate is measured (calibration, below), and whose image at
  full size fits `DESK_SPRITE_FRAME_NS` (15.625 ms, the rest of the refresh is the uncovered rows') at that
  rate (`anim3d.c desk_anim3d_prepare`). Otherwise round 4 (the ring hold) or round 2 as before. Opening kinds
  (open, restore, maximise) keep round 4: their commit uses the off-screen rows the 3D heap would take.
- **Calibration.** The machine's 3D fill rate is measured before any motion depends on it, so a slower engine
  than the model's never shows a long first frame: once a session, in the desktop's idle turns
  (`compositor.c desk_accel_cache_step` → `anim3d.c desk_anim3d_idle`), as soon as a window above the CPU image
  budget is on the screen (a close or minimise the 3D path would carry may follow), one step a turn: OPEN; one
  strip (at most 512x62) of that window from the RAM frame, loaded; the probe
  (`sdk/mesa/compositor.c cm_comp_probe`: that strip drawn at scale one as quads tiling the window's frame into
  the private front plane, then `glFinish`, i.e. Mesa's BCI event waited for; never presented), timed;
  CLOSE. The fill rate is the probe's time less Mesa's submission (150 us) over its pixels; the frame's rate is
  that plus the BCI box copy (13 ns a pixel, measured on the T23); the frames refine it (`learned_ps`). Record
  `[desktop] anim3d calibrate box= px= open_us= probe_us= fill_ps= rate_ps= result=`. Until it has measured,
  a large close takes round 4 (`gpu=uncalibrated`). A refusal (3D not qualified yet, a game has the device) is
  asked again after 10 s; three refused OPENs end the attempts for the session; a fault of the probe ends the
  3D path for the session (`gpu=disabled`). When the device closes the desktop reads the new cache epoch at
  once, so the idle turns rebuild the 2D off-screen cache.
- **Order.** The device opens in the click's turn, before the hold is chosen (`desk_anim3d_prepare`, about
  7 ms before the first frame): an OPEN the kernel refuses (a client opened after the QUERY, the heap or the
  engine not available, the display no longer the desktop's) is a refusal, never a fault, and leaves the
  motion to round 4's ring hold, whose off-screen rows the 3D heap would have taken (resumed run of this
  round, 2026-11-22: before, the OPEN ran in the first frame and its refusal left a hold without those rows,
  a 27 ms commit). The OPEN's handover of the 2D off-screen rows (a new cache epoch) is learnt by the next
  frame's `vram_query` before any engine copy; the hold's own placement in those rows is bookkeeping only
  and is released at once (`desk_hold_begin_sprite`, no ring). The first frame binds the image (no strip
  beside the change's own work, such as a minimise's taskbar); the image waits at its start (the motion's
  clock stopped) while the strips upload (from the second frame, as many as 6 ms of a frame allow, at least
  one; the staging beside them leaves the frame 11 ms) and the scene behind is staged; then the motion runs:
  every opaque frame is a 3D frame plus the uncovered rows, no staging beside it. The fade (the second half: a third of the window's area at most) is
  drawn and blended by the CPU (round 2), and the device is closed at that switch. The window is gone at the
  last frame (the hold's commit presents the last image's rows). Beyond `DESK_GPU_LOAD_NS` (300 ms) of
  loading the change goes without an image (round 3's hold). Each frame's 3D step (`compositor.c
  redraw_frame`, `desk_anim3d_frame`) runs after the frame's own presents and its marker wait; the OPEN (in
  the click's turn, after the last frame's marker wait) takes the 2D off-screen rows only with the 2D engine
  idle (`savage2d_cache_transfer` refuses otherwise: round 4 then).
- **Faults.** Every refused request after OPEN ends the client in the helper (Mesa would `exit(1)`): Mesa is
  told every later request succeeded and nothing more reaches the kernel. EACCES (a game took the device, a
  lease) ends this motion's 3D path (`gpu=yield`); anything else is a fault: the 3D path is off for the rest
  of the session (`gpu=fault`, then `gpu=disabled`), as the kernel's own quarantine leaves 3D off. Before the
  image moved the motion goes on without an image (`desk_animation_imageless`); after, it ends at once (its
  hold commits), the failed frame's box composed and presented by the CPU in the same frame.

### 16.3 Measurements (host T23 model `t23hw`, `DESKACCEL_ONLY=anim3d`, every frame checked against the software scene)

Rates: the calibrated t23hw profile (composition 95 ns a pixel, the engine copy 13 ns a pixel, WRITE replay
32 ns a byte, row present 7.46 ns a byte in the model) and the 3D backend model of `deskaccel_test.c`
(textured fill 7 ns a pixel, the kernel's box copy at the engine copy rate, 60 us a DRM request, 150 us of
Mesa submission a frame, 7 ms to open, 32 ns a byte of uncached upload plus 20 ns a texel of Mesa's texstore
and tiling). Figures and the before/after table: `docs/validation/fx-anim3d.md`.

| motion | round 4 (before) | 3D path (after) |
| --- | --- | --- |
| close, maximised 1024x712 | 9 frames, no image, 13.5 ms | 29 frames / 61 fps / 15,654 us, image from full size, 6 3D frames of at most 14.4 ms |
| minimise, maximised | 11 frames, no image, 15.9 ms | 29 / 61 / 15,659 us, image moved |
| close, 800x600 | 17 / 65 / 13,472 us, image from 0.56 | 27 / 61 / 12,523 us, image from full size |
| minimise, 800x600 | 21 / 62 / 12,303 us, image from 0.57 | 27 / 61 / 13,176 us, image from full size |

The 3D motions start about 270 ms (maximised) and 230 ms (800x600) after the click: the device's opening
(7 ms) and 24 or 20 strips (125 ms of upload at the uncached rate) beside the staging of the scene behind
(70 ms of composition); the motion itself is 200 ms at 60 frames a second.

The calibration (16.2), in the setup's idle turns with the 800x600 window: OPEN 7,060 us, probe 3,807 us over
505,362 px, fill 7,237 ps (the model's 7,000 plus Mesa's requests), frame rate 20,237 ps a pixel; nothing
presented (every later frame equals the software scene). A close before it (`gpu=uncalibrated`) takes round 4:
9 frames, 13,482 us, no image; the idle turns after it calibrate. Sensitivity (`GPU_FILL_PS`, the whole
scenario): at 10 and 13 ns the calibration measures 23,237 and 26,237 ps, a maximised image (729,088 px) does
not fit 15.625 ms, so maximised closes and minimises keep round 4 (`gpu=slow`, 13,482 and 15,882 us, no
image) and 800x600 ones still move through the 3D engine within a refresh (12,666 / 13,180 us at 10 ns,
14,134 / 14,136 us at 13 ns, image from full size). The breakpoints: a maximised image takes the 3D path up
to about 7.9 ns of fill; its frames would stay within 16.7 ms up to about 8.45 ns.

### 16.4 Records and self-test

`[desktop] animate` gains `path=` (`3d`: the 3D engine drew its large frames; `blit`: round 4's ring hold;
`cpu`), `tex_upload_us=` (opening and strip uploads), `gpu_frames=`, `gpu_us_max=` (the longest 3D frame:
draw, submission and the completed box copy), `gpu_px_max=`, `gpu=` (on, off, unavailable, refused, memory,
slow, busy, lease, yield, fault, disabled, late, cursor, uncalibrated) and `gpu_rate_ps=` (the measured 3D
rate a pixel the choice was made with; 0: none). The calibration writes `[desktop] anim3d calibrate`
(16.2). The kernel writes `[display] desktop-3d first-frame`,
`[display] desktop-3d refused` and `[3d] desktop yield`; the Savage module's `[3d] mesa open/heaps/close`
records name the desktop's client (`agp=desktop`). The self-test (`apps/areatest/model.c`) judges a
3D-carried record as every window animation (fps, frame time, frames: the thresholds apply to maximised
windows too) and fails `anim_3d_no_image` when a large close or minimise drew no image although the 3D path
should have carried it (`gpu=` slow, memory, late, fault, disabled, unavailable or uncalibrated); figures `anim_gpu=`,
`anim_gpu_us=`.

### 16.5 Limits

- **Pre-motion delay** of 230-270 ms (16.3): the strips' upload is the kernel's uncached store per word
  (`savage3d_mesa_transfer`). Linux maps the frame buffer write-combined for exactly these uploads
  (`savage_driver_firstopen`, `arch_phys_wc_add`; xf86-video-savage maps it `PCI_DEV_MAP_FLAG_WRITE_COMBINE`):
  with the round-4 MTRR mechanism extended over the 3D heap the upload would take about 20 ms. Decision for
  the lead (16.6).
- **The first 3D frames are at the refresh's edge** on the T23 model (15.65 ms): fill plus copy is 20 ns a
  pixel at the assumed 7 ns fill. The calibration decides on the machine: above about 7.9 ns of fill a
  maximised window keeps round 4 (`gpu=slow`, no image, the self-test's `anim_3d_no_image`), an 800x600
  window (its 806x627 frame) keeps the 3D path up to about 17 ns. On the T23 the chip's memory (143 MHz SDR,
  about 8 bytes a pixel for the texel read and the write) makes a fill near the copy's 13 ns possible: then
  only windows up to about 580,000 pixels move through the 3D engine.
- **A close before the calibration** (a large window closed in the same instant it appeared, no idle turn in
  between) takes round 4 (`gpu=uncalibrated`).
- **A fault or a game's OPEN during a 3D motion** ends it with one long frame (the hold's commit, 34-38 ms in
  the model: its rows were the 3D heap, so round 4's ring cannot take over mid-motion). Both are exceptional.
  An OPEN refused at the motion's start (a client racing the desktop's QUERY, the heap or the engine not
  available) keeps round 4 (9 frames, 13,482 us, no image, as before this lane).
- **The 2D off-screen cache** (wallpaper copies, page 1) is taken by the 3D heap for the motion and rebuilt
  in idle turns afterwards.
- **Opening kinds** of maximised windows keep round 4 (their commit uses the off-screen rows).
- Seen beside this work, not caused by it (fx-animfluid's path): on the model, the restore from the taskbar of
  a maximised window right after a round-4 minimise has a 17,047 us frame (the same without any 3D device use);
  after a 3D minimise it is 14,656 us.
- Nothing of this has run on the trial machine: the lead's checks are in the report
  (`build/codex/anim3d-report.md`).

### 16.6 Decisions for the lead

1. Write-combined uploads into the 3D heap (Linux's `savage_driver_firstopen` mapping): removes most of the
   pre-motion delay; a kernel change in the Savage 3D owner (MTRR range over the heap, a WC alias for
   texture transfers, the drain before the engine reads).
2. 800x600 windows: the 3D path moves them from full size after about 230 ms; round 4 moves them from 0.56
   at once. The code takes the 3D path for every box above the CPU budget.
3. The desktop links the native static Mesa (`build_desktop.py`, Savage family only): build time and the
   desktop's size grow accordingly.
4. The calibration uses the 3D engine once a session, in idle turns, as soon as a window above the CPU
   budget is on the screen (about 15 ms of engine work and the 2D off-screen cache rebuilt afterwards), even
   if that window is never closed; it is what keeps every frame within a refresh on an engine slower than
   the model's. A close before it is counted by the self-test (`anim_3d_no_image`, `gpu=uncalibrated`).

### 16.7 Round 2 (lead decisions of 2026-11-22 08:33)

The lead accepted the CPU fade (decision 3) and the once-a-session calibration (decision 6); the other
decisions changed the design as follows. Evidence: `docs/validation/fx-anim3d.md`, "Round 2".

**Integration (decision 0).** The merge of `wt/beta-img53L` gave DRM kind 10 to fx-q3cpu's
`CIUKI_DRM_CONTROL_REF`; `CIUKI_DRM_PRESENT_BOXES` is now kind 11 (`abi.h`, `abi_layout_test.c`). Since
fx-q3cpu rounds 3-4 every `CONTROL` and `CONTROL_REF` runs in the calling thread
(`render3d_transport.c direct_control`), which knew only the lease and the window drawable: the desktop's
command buffers (Mesa savage sends `CONTROL_REF`) would all have been refused with EACCES. The direct path
now routes the desktop token through `display_desktop_drm_control`, as the worker does. fx-q3cpu round 6's
shadow status page attempt (`savage_shadow_client`: two durable marker writes) is not made for the desktop's
client, as AGP is not (a page a game turned on serves it too).

**Write-combined texture uploads (decision 1).** Sources: Linux v6.1 `savage_bci.c` 586-656
`savage_driver_firstopen` maps the frame buffer `_DRM_FRAME_BUFFER, _DRM_WRITE_COMBINING` (647-648; for
the SuperSavage "Automatic MTRR setup will do the right thing", 638) and the tiled aperture the same way
(652-654); Mesa 7.11.2 `savage_xmesa.c` 234-235 points the card texture heap into that frame-buffer map
(`texVirtual[SAVAGE_CARD_HEAP] = pFB + textureOffset`) and `savagetex.c` 267/290 `savageUploadTexLevel`
stores the tiled texels there. A CiukiOS client never maps video memory: its texels reach the heap through
`cm_texture_update` (the port's line in `savagetex.c` 1067-1068) and the kernel's transfer. Now:
- `savage3d_owner.c heap_wc_map`: when a Mesa client reserves the heap (`reserve_heap`, not the boot
  qualification), the framebuffer's MTRR range is extended to the heap's end
  (`mtrr_framebuffer_extend`, round 4's mechanism) and a kernel-only write-combined alias of the heap is
  mapped (`vmm_alias_write_combined`); it is drained and revoked before the claim is quiesced
  (`release_proof`). Record `[3d] texture-wc heap_first= bytes= wc= mapped=` when the state changes.
- `savage3d.c savage3d_mesa_transfer`: a card-texture upload is one CPU copy per 64 KiB through the alias
  (`savage3d_device.write_block`), after the engine is idle (`savage3d_mesa_sync`, as before) and drained
  before the next command can read it (`cpu_write_drain`); without an alias the uncached word stores remain.
  `[3d] mesa texture wc_bytes= uc_bytes= lazy_zeroed_bytes= lazy=` (at close) counts both per client.
- T23 model: an upload costs the transport's copy (1.67 ns a byte) plus the write-combined store at the
  row present's rate (7.46 ns a byte in the model, 6.33 on the T23) plus Mesa's 20 ns a texel: 1.91 ms a
  128 KiB strip (calibration `load_us=1912`), against 4.9 ms uncached. The 24 strips of a maximised window
  take 46 ms instead of 118 ms.

**Zero-fill (decision 4).** The desktop's client is zero-filled like every client; the exception of round 1
is gone. Its planes (front, back, depth and their guards: 7,892,992 bytes at 1024x768x32/Z16) are filled at
OPEN by the same engine fills as every client's heap (`mesa_open`, synchronous). Its card texture heap
(4.28 MiB) is zeroed lazily instead, page by page at first use, as Linux TTM clears memory when a buffer is
allocated rather than the pool when a client opens (sources in `docs/design/mesa-drm-port.md`, round-2
amendment): a DRI1 Savage client sub-allocates that heap in user space (Mesa `texmem.c`), so the kernel
learns a page's first use when the client uploads into it (`mesa_transfer`: the uncovered rest of each stale
page it writes is zeroed first) or reads it, or when a verified command buffer samples it (the verifier's
footprint check `mesa_drm.c texture_valid` calls the new `mesa_drm_host.use`, which zeroes the stale pages
of the footprint before the words reach the engine). Game clients keep the whole heap filled at OPEN. Cost
measured on the model: the planes' fill is 25.6 ms of the click's turn at the engine's measured T23 rate
(12.95 ns a 32-bit pixel, measured for copies: no fill rate was ever measured; a solid fill writes half
the bytes of a copy), against 41 ms for the whole heap; the lazy texture heap zeroes nothing on the
animation's path (every page a strip samples was uploaded whole first: `mesa_anim3d_test.c` checks all 312
footprints). Record `[3d] mesa zero bytes= us= lazy_texture= texture_bytes=` at every OPEN, and
`lazy_zeroed_bytes=` in `[3d] mesa texture` at close.

**Windows round 4 moves with an image (decision 2).** The calibration also times one strip's upload
(`[desktop] anim3d calibrate ... load_us= upload_ps_b=`). `desk_anim3d_prepare` predicts the 3D motion's
start from the click: the calibrated OPEN (with the planes' fill), then whole waiting frames for the strips at
the calibrated rate and the scene behind staged before the image moves (`desk_sprite_stage_ps`), each frame
doing three quarters of its work budget (half for an open or restore, whose fade-in frames the CPU draws
meanwhile), then the first moving frame. A window that is not maximised (round 4 moves its image at once,
from its ring cap) takes the 3D path only when that start is within two refreshes (`DESK_GPU_START_NS`);
otherwise round 4 (`gpu=start`). Any motion whose predicted start leaves less than two refreshes of
`DESK_GPU_LOAD_NS` (300 ms) keeps the paths of before (`gpu=load`, counted by the self-test as a missed 3D
motion): without the write-combined alias a maximised close would otherwise start late and end with a
whole-box commit. A maximised window otherwise takes the 3D path whatever its start (round 4 changes it
without an image). Record fields `start_us=` (click to the end of the first frame
that showed the image moved) and `gpu_start_us=` (the prediction); self-test figure `anim_start_us`.

**Waiting frames.** The screen does not change while the image waits for its device, strips and staging, so
a waiting frame's load step now fills the frame's work budget (13/16 of a refresh from the frame's begin,
`DESK_GPU_FRAME_WORK_NS`), at least one strip, after a staging slice sized with a 2 ms reserve for it
(round 1: 6 ms of strips and an 11 ms reserve).

**Measurements (T23 model, `DESKACCEL_ONLY=anim3d`, every frame checked against the software scene).**

| motion | round 1 | round 2 |
| --- | --- | --- |
| close, maximised | 3D, 29 frames, 15,654 us max, start about 270 ms, tex_upload_us 124,831 | 3D, 22 frames, 62 fps, 16,021 us max, `start_us=205441` (predicted 249 ms), tex_upload_us 78,541 (OPEN with the planes' fill 32.7 ms, 24 strips 45.9 ms) |
| minimise, maximised | 3D, 15,659 us max | 3D, 22 frames, 16,064 us max, `start_us=215309` |
| maximise to maximised (from 800x600) | round 4, 10 frames, no image | 3D, 18 frames, 61 fps, 14,868 us max, commit 10,442 us, `start_us=126545` (waits for its strips) |
| restore of the maximised window from its button | CPU, 18 frames, 14,656 us (merged base: 17,723 us), image from 0.56 | 3D, 18 frames, 63 fps, 14,880 us max, commit 11,415 us, `start_us=37289` |
| open of the maximised window | (not measured) | 3D, 18 frames, 63 fps, 14,868 us max, commit 10,442 us, `start_us=35329` |
| close, 800x600 | 3D from full size, 12,523 us max, start about 230 ms | round 4 (`gpu=start`, predicted 216 ms): 18 frames, 13,648 us max, image from 0.34, `start_us=4822` |
| minimise, 800x600 | 3D, 13,176 us max | round 4 (`gpu=start`): 22 frames, 12,346 us max, image from 0.34, `start_us=12426` |

Where a maximised close's 205 ms go: the click's turn (OPEN 7 ms, the planes' zero-fill 25.6 ms), then the
waiting frames do the scene behind (739,328 pixels at the model's 95 ns: 70 ms) and the 24 strips (46 ms) at
about 12 ms of work a refresh, then the motion. The model's harness now asks for a waiting frame at the next
refresh as `desktop.c desktop_pause_ns` does for present damage (it waited for the motion's next tick
before, 240 ms). The click's own copies (the image, the hold's frozen box: about 10 ms of RAM copies on the
T23) are not priced by the model. The lead's target of about 30 ms is met on the model by an open (35 ms) and
a restore (37 ms) of a maximised window, whose first half the CPU draws while the strips upload; not by a
maximise (127 ms: opaque from its start, it waits for its strips) nor by closes and minimises (205-215 ms):
their CPU work before the first moving frame is about 150 ms with any order, because the image may not
shrink before the scene it uncovers is staged and a full-size 3D frame (14.4 ms of engine time the CPU waits
for) leaves no room to stage beside it. Options are in 16.8.

**Opening kinds (decision 7).** An open, a restore out of the taskbar button and a maximise of a window
that is maximised after the change, whose image is above the CPU budget, take the 3D path, the close's
motion reversed (`client.c animation_at`, `anim3d.c`):
- The image is the window drawn alone at its frame (`desk_sprite_take`), for a maximise too (the CPU path
  enlarges the old window's snapshot): the motion's last frame is then exactly the window.
- Smoothstep growth; the fade-in over the first half (the close's fade-out mirrored: an open and a restore
  out of the button) is drawn by the CPU while the image is at most 31.6% of its area, and the strips upload
  beside those frames; the 3D engine draws from the first opaque frame. A frame that would be opaque before
  the strips are in waits where the image is (the motion's clock held, at most `DESK_GPU_LOAD_NS` from the
  click); a maximise (opaque throughout) waits at its start with its image not drawn (the hold's frozen
  image shows the window as it was).
- The last frame is the whole image at the window's frame drawn exact: GL_NEAREST at scale one
  (`sdk/mesa/compositor.c cm_comp_draw_exact`, Mesa `savagetex.c` 1124-1127 `TFM_Point`), one frame more
  after the motion's time (`desk_anim3d_final`).
- The at-end hold keeps no off-screen rows (the 3D heap). `compositor.c desk_hold_gpu_cover` copies the
  window's image into `next` over the part of its frame no window or bar covers (`copy_occluders`, at most
  32 boxes: otherwise the paths of before) instead of composing it; damage noted inside the frame during
  the hold is staged and presented as before (`gpu_changed`). The commit copies `next` into RAM and presents
  only the rest of the box (the shadow, what covers the frame, the button, later paints). A 3D path lost
  before the last frame ends the motion and the commit presents the whole box (`desk_hold_gpu_uncover`).
- `hold_fit` prices the image's place at the 3D rate while the 3D engine draws it (as `sprite_fit` does for
  a close), so the hold's remaining slices are not starved.
Measurements: `docs/validation/fx-anim3d.md`, round 2.

### 16.8 Decisions for the lead (round 2)

1. The ~30 ms start for maximised closes needs either (a) the scene behind a large window staged ahead in
   idle turns (and kept valid against damage), or (b) asynchronous 3D frames: `PRESENT_BOXES` returning before
   its copy completes (one frame in flight with a ticket, as fx-agpport Part B does for the lease
   presentation) so the CPU stages the uncovered rows while the engine draws. Both are beyond this directive.
2. Decision 4 (planes zero-filled at OPEN) and decision 2 pull against each other on the Savage: the 25.6 ms
   fill (model rate) alone is close to two refreshes, so an 800x600 window keeps round 4 on the T23 model. A
   lazily zeroed front plane (zeroed by tile rows as draws first touch them) would remove most of it; it needs
   draw-extent tracking in the verifier.
3. Without the write-combined alias (MTRR range refused) the model's uploads are uncached and a maximised
   close, an open and a restore would not have their strips within 300 ms: they keep the paths of before
   (`gpu=load`, a self-test failure), a maximise still takes the 3D path (start 260 ms).
4. Opening kinds (decision 7): a maximise moves the window's new content (drawn alone at its new frame)
   from the old frame, not the old window enlarged as the CPU path does: confirm. The change touches
   fx-animfluid's at-end hold (`desk_hold_begin_rows`, `hold_note`, `hold_commit`, `hold_fit`): review with
   that lane.

### 16.9 Round 3 (lead decisions of 2026-11-22 11:32)

The lead asked for a maximised window's close that starts within two refreshes of the click (round 2:
205 ms), lazily zeroed planes for every client, the write-combined range for every Mesa client with
Quake III's upload time recorded, and the desktop's real size. Evidence: `docs/validation/fx-anim3d.md`,
"Round 3".

**Sources (researched 2026-11-22).**
- Mesa 7.11.2 `savageioctl.c` 457-473 `savageSwapBuffers`: with `sync_frames` off the swap emits an
  event after the frame and waits for the previous one first ("don't sync, but limit the lag to one
  frame"): one frame in flight, the model of the asynchronous desktop frames below.
- Linux v6.1 `savage_state.c` (`third_party/linux-savage-drm`): `savage_dispatch_draw` (971-) emits the
  clip rectangle of each box (985) before that box's draws, so a draw's pixels lie inside its vertices'
  bounds and that rectangle; `savage_dispatch_clear` (827-) fills the boxes of the planes its flags name,
  `savage_dispatch_swap` (908-) copies back to front box by box.
- Mesa 7.11.2 `savage_3d_reg.h` 450-468 (`savageRegZBufCtrl_s4`: `zBufEn` bit 5) and `savagestate.c`
  486-547 `savageDDDepthFunc_s4` (Z on for the depth test, for stencil, and while colour writes are off;
  off otherwise): the depth plane is touched only with `zBufEn`.
- xf86-video-savage 2.3.9 `savage_driver.h` 253-264 (`TILE_SIZE_BYTE` 2048, `TILEHEIGHT` 16,
  `TILEWIDTH_16BPP` 64, `TILEWIDTH_32BPP` 32) and `savage_driver.c` 4062-4089 `SavageDoAdjustFrame`
  (a tiled surface's address of (x, y): `top * lDelta + left * tile_size / TILEWIDTH`): row-major
  2 KiB tiles, one tile row = 16 scanlines of the pitch.
- Linux 6.18 `include/drm/ttm/ttm_tt.h` 61-62 and 266-276 (`TTM_TT_FLAG_ZERO_ALLOC`,
  `ttm_tt_mark_for_clear`: pages cleared when populated, not the pool at open), as in round 2.
- The trial machine's Quake III texture burst: `docs/validation/fx-gq3.md`, boot 36 (`upload_bytes=12228608`,
  `transfer_us=352261`).

**Why the close could not start within two refreshes with the two means alone.** The round-2 close
spent 33 ms opening the device (7 ms) and filling its planes (25.6 ms), 70 ms staging the scene behind
and 46 ms uploading 24 strips before its first moving frame. Lazy planes (item 2) remove the fill and a
scene staged ahead (item 1) the 70 ms; asynchronous frames let staging run beside 3D frames; but the
24 strips are 3 MB of texels that must reach video memory before the first frame that moves the image
(at least 18.5 ms of write-combined stores on the T23 plus Mesa's tiling: 46 ms in the model). So the
focused maximised window's strips are also kept resident ahead of time, in the same idle turns and with
the same invalidation as the scene. That device stays open while the window is focused: decision 1 in
16.10.

**What changed.**
- **Lazy planes for every client** (`savage3d_owner.c mesa_open`, `lazy_range`, `mesa_plane_use`;
  `mesa_drm.c draw_planes`, `ciuki_savage_clear`, `ciuki_savage_swap`, `ciuki_emit_clip_rect`; two
  `CIUKI_DRM_PORT` hooks in `savage_state.c`). Nothing is filled at OPEN any more, for the desktop's client
  and for games alike (one rule): every 4 KiB page of the private heap except the guards starts stale. A
  page is zeroed (a CPU store through the write-combined alias, as round 2's texture pages) before its first
  use: a verified draw (its vertices' bounds a pixel wider, inside the clip rectangle emitted for its box,
  into the colour plane DESTCTRL names and, with `zBufEn`, the depth plane), a CLEAR or a SWAP (their boxes;
  the tiles a full-mask clear or a swap's front destination writes completely are marked clean without
  zeroing), a presentation (the boxes it copies, the whole plane for a lease), a transfer (the rows it
  touches), a texture footprint or upload (round 2). The engine never touches a stale page, so no wait.
  Per-plane stale counters make the per-draw check free once a plane is clean. Records:
  `[3d] mesa zero bytes=0 ... lazy_texture=1 texture_bytes= lazy_planes=1`, and at close
  `[3d] mesa texture ... plane_zeroed_bytes=`. A game's first frame (a full clear, then the swap) zeroes
  nothing; the desktop's front plane is zeroed under each image box the first time (2.9 MB for a
  maximised window, 21.7 ms of the model's stores), so the desktop uses those pages ahead (below).
- **Asynchronous 3D frames, one in flight** (`CIUKI_DRM_PRESENT_ASYNC`, abi.h; `display_drawable.c`;
  `render3d.h R3D_WINDOW_ASYNC/FINISH/RELEASE`; `savage3d.c mesa_present_from`; `sdk/mesa`
  `cm_comp_present_async`, `cm_comp_finish`; `anim3d.c desk_anim3d_fence`). On the Savage's retained ring
  (`present_overlap=1`) a desktop frame's copy is queued behind its draw and the call returns; the claim
  stays parked with them. At the next frame's start (`redraw_frame`, before its first access to the screen)
  and at every idle turn (`desk_accel_cache_step`) the desktop finishes it (a PRESENT_BOXES with no box:
  `savage3d_mesa_sync`, the engine back to the 2D owner). Without the retained ring the copy completes in
  the call as before (the reply says which). A synchronous desktop copy now also gives the engine back
  (`R3D_WINDOW_RELEASE`): on the retained ring it used to stay parked, refusing the desktop's own CPU
  presents (`fbdev` `accel_inflight`) until the display worker's 20 ms release. The last 3D frame before
  the CPU's fade, and an opening motion's exact last frame, are synchronous, so the CPU frame after them
  never starts by waiting for the engine. With asynchronous frames the image moves as soon as its strips
  are in: the hold's own gate stages what each frame uncovers first, and the rest of the staging runs after
  the frame's 3D step while the engine draws (`compositor.c sprite_stage_after`).
- **The scene behind the focused large window, staged ahead** (`compositor.c prestage_step`,
  `desk_hold_adopt_prestage`, `desk_prestage_px`). The focused maximised window (`desk_anim3d_candidate`)
  has its scene behind composed in idle turns (4 ms of composition a turn, the window left out of the
  scene), as its close's or minimise's hold would stage it. Damage noted inside its box is composed again,
  except the window's own (`desk_damage_owner`: its paints, its activation restyle, its raise, its removal
  and its disappearance in `desk_scene_reconcile`, inside its frame or its old outer box). The hold of its
  close or minimise takes the buffer and the parts still to compose; the parts its own damage adds in the
  click's turn stay out (the attribution is by slot and window id). Fixed with it (code reading):
  `stage_region` staged at most 64 rectangles of what a frame uncovers while the frame marked all of it shown
  (now every rectangle); and `hold_note` re-staged whole rows of the box for any damage, which only a hold
  with off-screen rows needs (a sprite hold now re-stages the parts).
- **Resident strips** (`anim3d.c resident_step`, `desk_anim3d_ram_changed`; backend `retain`). In idle
  turns, once the calibration has measured this machine: the device opens for the focused maximised window
  (after 100 ms without a change of it), its 24 strips load from the RAM frame (at most 4 ms of work a
  turn), then its front-plane pages are used through probe draws sized to the turn's budget (the kernel
  zeroes them then). A composition of the RAM frame over the window (`scene()`, the hold commits) marks the
  strips under it stale; they load again after the window has been quiet 100 ms. The close or minimise of
  that window binds the strips to its image (`cm_comp_retain`), loads only the stale ones, and moves with its
  first frame. Any other motion closes the device first and the compositor learns the cache epoch at once
  (`desk_accel_rows_back`), so the 2D paths get their off-screen rows. The candidate is a maximised window
  only: it hides the wallpaper and cannot be dragged, so the 2D cache the 3D heap takes serves nothing it
  shows (decision 1).
- **The fade of a 3D close.** The CPU takes the image for the fade (it blends over the scene, which the
  front plane does not hold) only once the image fits half the CPU image budget (that frame also composes
  the scene under the image, about 67 ns a pixel against the image path's 40); the fade then runs from that
  moment to the end (`client.c gpu_fade_from`). Before, the hand-over at the motion's half drew and blended
  about 300,000 pixels on the CPU in one frame (19.9 ms in the model; round 2 escaped by its frame phase).
- **Calibration.** The probe's box has its plane pages used first (untimed probes, a slice a turn), so the
  timed probe measures the fill alone.
- **Start prediction** (`predicted_start`): no opening when the device is open, the stale strips only for a
  resident window, the front-plane pages to use, and the staging less the pixels staged ahead (none with
  asynchronous frames: the hold stages beside them).
- **Records.** `[desktop] animate` gains `gpu_async=` (frames whose copy stayed queued), `gpu_wait_us_max=`
  (the longest finish), `resident=` (strips found loaded / the image's) and `prestaged_px=`; the
  resident device's faults write `[desktop] anim3d resident error= result=`.

**Measurements (T23 model, `DESKACCEL_ONLY=anim3d`, every frame checked against the software scene).**

| motion | round 2 | round 3, asynchronous frames (`present_overlap=1`) | round 3, synchronous (`GPU_ASYNC=0`) |
| --- | --- | --- | --- |
| close, maximised | 22 frames, 16,021 us max, `start_us=205441` | 14 frames, 14,396 us max, `start_us=18470`, resident 24/24, 729,088 px staged ahead | 13 frames, 16,021 us max, `start_us=32690` |
| minimise, maximised | 22 frames, 16,064 us max, `start_us=215309` | 13 frames, 11,259 us max, `start_us=19142`, 716,326 px staged ahead | 16,553 us max, `start_us=32717` |

Two refreshes are 33,333 us. Other rows (maximise, restore, open of a maximised window, 800x600 windows,
faults, yields, refusals) keep their round-2 results within a refresh; the 800x600 close and minimise
keep round 4 (`gpu=start`): their 22 strips (42 ms of uploads in the model) and front-plane pages (15 ms)
alone exceed two refreshes, and they get no resident strips (decision 2). Quake III's texture burst in
the model: 394 ms with the uncached stores (352 ms measured on the trial machine), 114 ms write-combined
(101 ms at the T23's measured 6.33 ns a byte).

### 16.10 Decisions for the lead (round 3)

1. **Resident strips.** The two means of the decision (asynchronous frames and the scene staged ahead) do
   not bring the close within two refreshes on their own: the 24 strips must be in video memory before the
   first moving frame (16.9). The desktop therefore keeps its DRM client open, with the strips of the
   focused maximised window, while that window is focused. Costs: the 2D off-screen cache (wallpaper and
   window caches, page flips) is the 3D heap meanwhile (behind a maximised window it shows nothing; any
   motion the 3D engine does not carry closes the device first); about 46 ms of uploads and 22 ms of plane
   zeroing in idle turns after the window has been quiet, and a strip again (1.9 ms) after a change of it;
   a game's OPEN takes the device as before. This departs from the original item 1's "for the animation
   only": confirm, or choose one of: no resident strips (the close starts about 120 ms after the click: the model's close without them, 118,697 us), or
   the device and strips prepared from the press of a caption button (the close acts on its release).
2. **800x600 windows** keep round 4 on the T23 model (start above two refreshes even with lazy planes).
   Resident strips for any focused large window would bring them to the 3D path, at the price of the 2D
   cache while such a window is focused and dragged (its drags use page flips and window caches).
3. **The desktop's asynchronous frames follow `present_overlap`** (the owner's display3d.cfg switch,
   default off): without it every desktop copy is synchronous (the close still starts within two
   refreshes on the model: 32.7 ms). Decide whether the desktop's client should use the retained ring
   whatever the switch.
4. **The fade of a 3D close starts later** (when the image fits half the CPU budget) and runs faster.
5. **Front-plane zeroing for cold motions.** A 3D motion whose device was not resident (an opening motion,
   a close right after a window appeared) uses its image box's plane pages in its waiting frames first
   (21.7 ms of the model's stores for a maximised window, beside the strips): accepted as part of the
   lazy rule, or prefer zeroing the desktop client's front plane with the engine (asynchronous fills).

### 16.11 Round 4 (lead decisions of 2026-11-22 17:40)

The lead accepted the resident strips with eviction (item 1), the 800x600 windows on the round-4 path (2), and
asked for asynchronous desktop frames whatever `present_overlap` says (3), the engine's solid fill for cold
motions (4), the scene and strips prepared when a maximised window appears or gains the focus (5), other
processes' windowed GL swaps that do not block the desktop (6), and the fault/yield frames under the budget or
explained (7). Evidence: `docs/validation/fx-anim3d.md`, "Round 4"; kernel amendment:
[mesa-drm-port, round 4](mesa-drm-port.md).

**Sources (researched 2026-11-22).**
- xorg-server 1.7.7 `exa/exa_offscreen.c` (`build/downloads/batch2/src/xorg-server-1.7.7` of the main
  checkout): `exaOffscreenAlloc` 165-280 evicts areas when an allocation does not fit; `exaFindAreaToEvict`
  92- picks the cheapest run of unlocked areas (`exaUpdateEvictionCost`: size over age, so recently used large
  areas are the dearest); `ExaOffscreenKickOut` 65-69 calls the owner's save callback and frees the area.
  Locked areas are never evicted.
- xorg-server 1.7.7 `hw/xfree86/dri2/dri2.c` 312-339 `DRI2CopyRegion`: a DRI2 swap is the driver's
  `CopyRegion`, a copy the server makes in its own command stream; no other client waits for it.
- Mesa 7.11.2 `savageioctl.c` 328-430 `savageDDClear` (full colour mask; the scissor is not applied there,
  337 "the cx,cy,cw,ch vars are currently ignored") and 576-600 `savageFlushCmdBufLocked` (with the scissor
  enabled the command buffer's boxes are the drawable's cliprects cut by it); `savagestate.c` 621-635
  `savageDDScissor` (buffered commands are flushed with the old scissor first). Linux v6.1 `savage_state.c`
  827-900 `savage_dispatch_clear`: one `BCI_CMD_RECT | BCI_CMD_SEND_COLOR` fill (ROP 0xCC) a box and plane.
  xf86-video-savage 2.3.9 `src/savage_exa.c` 249- `SavagePrepareSolid`/`SavageSolid`: the X driver's solid
  fill is the same BCI rectangle command (it declines 32 bpp pixmaps, "HW seems to ignore alpha": the
  desktop's XRGB front plane never shows its top byte).
- Mesa 7.11.2 `savageioctl.c` 457-473 `savageSwapBuffers` (one frame in flight), as in round 3.
- CiukiOS kernel: `s3savage/owner.c savage2d_cache_transfer` (the 3D client takes every off-screen row:
  `s->rows=s->height`), `savage3d.c savage3d_mesa_poll` with `savage3d.h SAVAGE3D_MESA_HOLD_US` (20 ms: a
  parked claim is released only after its client queued nothing for that long), `fbdev.c present_begin` and
  `fbdev_render3d_park` (a parked claim keeps `drawing` and `accel_inflight`).
- Microsoft, `IDirectDrawSurface7::Restore`
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore>):
  after a surface loss (a mode change, another program's exclusive access) Restore reallocates the memory
  but "does not reload any bitmaps": the program redraws everything. Microsoft, "Timeout detection and
  recovery" (<https://learn.microsoft.com/windows-hardware/drivers/display/timeout-detection-and-recovery>):
  after a GPU hang (2 s default) the driver resets the GPU and the graphics stack redraws the desktop (a
  visible flicker).

**Item 1: eviction of the resident strips.** The 3D client takes all the off-screen memory (12,382,208 bytes
on the T23), so while the strips are resident the 2D path has neither page 1 (flips), nor a banded move's
staging rows, nor its caches (wallpaper, window contents). Now:
- A window move's frame evicts them before it places anything there (`compositor.c present_move` →
  `anim3d.c desk_anim3d_evict`: the idle device closed, record `[desktop] anim3d evict close_us= count=`,
  then `desk_accel_rows_back` learns the new cache epoch), as `exaOffscreenAlloc` kicks out a removable area.
  Nothing is saved: the strips are a copy of the RAM frame.
- When the focus goes from the resident window to a window that is not maximised (a press on another window,
  whose drag follows), they are evicted in that input turn (`input.c desk_focus` → `desk_anim3d_focus`),
  before the press's frame, instead of at the next idle turn or in the first move frame (whose phase the
  CLOSE pushed against the beam). Not when the focus moves to no window (the Start menu, which gives it back:
  `candidate` uses `menu_focus`; the desktop: the idle turn decides), nor when the window is minimised or
  closing (its motion takes the strips over).
- They are built again in the first idle turn without a window moving and with page 1 not shown (a page 1
  kept placed is a cache the device's OPEN takes back, `resident_step`), if a maximised window has the focus.
- The idle turns' caches do not evict them: while a maximised window has the focus they are the more useful
  area (EXA's cost rule: recently used and large).
Measured on the T23 model with the T23's 16 MiB (`TABLE t23hw anim3d-2d-*`, the 3D heap the whole off-screen
area), round 2 (no resident strips: the 2D caches built in idle turns), round 3 (resident, no eviction),
round 4 (eviction):

| 2D work over the focused maximised window | round 2 | round 3 | round 4 |
| --- | --- | --- | --- |
| a small window raised (taskbar) and dragged 2 s across it: frames, worst / average frame, input to frame | 119, 30.43 / 4.86 ms, 43.1 ms | 119, 41.87 / 4.87 ms, 46.5 ms | 118, 41.87 / 5.00 ms, 57.6 ms |
| the same: banded moves, moves without staging rows, torn frames | 2, 0, 1 | 0, 1, 0 | 2, 0, 0 |
| the Start menu opened and closed 10 times: worst / average frame | 23.93 / 23.93 ms | 23.83 / 23.83 ms | 23.83 / 23.83 ms (no eviction, strips kept) |
| its content scrolled 40 times (hinted): worst / average frame | 157.00 / 157.00 ms | 156.24 / 156.24 ms | 156.24 / 156.24 ms |

- The moves get their memory back (round 3 found no staging rows for a downward move; round 4 bands it as
  round 2 does) and tear no more than round 2.
- The drag is not as fast as round 2's: its first frame (the press: the small window raised above the
  maximised one) costs 41.87 ms against 30.43, because round 2 showed that window from its video-memory
  cache (300 rows: an engine copy) while rounds 3 and 4 replay its 469 KiB as WRITE records (40 ns a byte in
  the model): its cache did not exist while the strips held the memory. The next frame starts later against
  the beam (its banded copy waits 17.8 ms instead of 2.3), so the drag's average is 0.14 ms worse and its
  worst input-to-frame time 14.5 ms worse. An eviction cannot bring back what the cache held: it is built
  again in idle turns. Decision 1 in 16.12.
- Menus and scrolling use no off-screen memory and are as fast as in round 2 (the Start menu frames are 24 ms
  and the model's scroll frames 157 ms in every round: the 800x600 surface of a maximised window is composed
  whole each frame in this model; neither is this round's).

**Item 3: asynchronous desktop frames always.** `savage3d_owner.c mesa_open` puts the desktop's client on the
retained ring whatever `display3d.cfg present_overlap` says (the switch stays the games', default 0); the
desktop starts each session expecting queued copies (`anim3d.c async_seen`) and turns that off only if a
reply says a copy completed (a kernel without the retained ring). With that, a cold close or minimise gives
its waiting frames to the strips first (`desk_anim3d_reserve_ns`: the hold stages beside the moving frames):
a cold maximised close now starts 103 ms after the click instead of 176 ms with the waiting frames of
before (one strip a frame beside 70 ms of staging; same model, measured during this round).

**Item 4: the engine's solid fill for the front plane.** A motion whose device was not resident (an opening
motion, a close of a window that just took the focus) fills its image box of the front plane with one queued
engine request after its strips (`anim3d.c clear_box` → backend `clear` → `sdk/mesa/compositor.c
cm_comp_clear`: Mesa's `SAVAGE_CMD_CLEAR`, the verifier's BCI rectangle fill), the box widened to whole 4 KiB
pages of 32x16 tiles, so the kernel marks every page clean and zeroes none with the CPU. The resident
strips' warm-up and the calibration's box use it too (the calibration's timed probe runs a turn later, after
the fence). T23 model, the cold maximise of the 800x600 window: start 82,981 us, 53.1 ms of loading, 0 KiB
zeroed by the CPU, against 116,892 us, 81.9 ms and 2,880 KiB with round 3's probe draws (the fill is 5.1 ms
of engine time, half the measured copy rate a pixel: no fill rate has been measured on the trial machine).

**Item 5: preparation when a maximised window appears or gains the focus.**
- A new candidate (a maximised window, after its first present, that appeared or took the focus) has its
  device opened and its strips loaded in the next idle turns without the 100 ms quiet time, which now applies
  only to changes of a window already prepared (`resident_step`: `seen_client`, `seen_id`).
- An opening motion through the 3D engine (open, restore, maximise of a maximised window) ends with its
  strips holding the window at its frame and its front plane drawn there: if the window is the candidate the
  device stays and those strips become its resident strips (`anim3d.c keep_opened`, reading the RAM frame
  from then on). The hold's commit marks stale only what differs from the image: outside what the 3D engine's
  last frame showed, the window's paints during the motion and a released part (`compositor.c hold_commit`).

| T23 model, maximised close | round 3's preparation | round 4 |
| --- | --- | --- |
| right after its 3D open: 0 / 50 / 100 ms later | 100,050 / 68,670 / 68,670 us | 19,701 / 18,470 / 18,470 us, `resident=24/24` |
| of a window that did not have the focus, 0 / 100 / 200 ms after the press that focused it | 103,050 / 68,670 / 18,470 us | 103,050 / 18,470 / 18,470 us |

(The round-3 rows are round 4's code with `desk_anim3d_prepare_round3`: the quiet time first and no strips
kept; they include round 4's strips-first waiting frames. Round 3's report gave about 120 ms for these
cases.) A close at the very press that focused the window (a keyboard close,
the taskbar's Close) has nothing prepared: 103 ms.

**Item 6: other processes' windowed GL swaps.**
- Every windowed DRM client's swap and repaint now gives the engine back when its copy completed
  (`display_drawable.c`: `R3D_WINDOW_RELEASE`), as the desktop's own synchronous copy does: no claim stays
  parked for 20 ms after another client's copy.
- While another client's claim is parked between its requests and nothing it queued writes the scanout, the
  desktop's row presents go through it (`fbdev.c present_begin_cpu`, the proof given at the park by
  `savage3d_owner.c mesa_park`); its engine requests and batches still wait for the client's requests (the
  engine is the client's, as an X server's 2D requests wait for a DRI1 client to release the lock).
- A batch the kernel refused at its admission (EBUSY, EAGAIN, EINTR: nothing ran) no longer counts as an
  engine failure in the desktop (`compositor.c redraw_frame`, f2-96's `accel_retry`): it made every retry a
  whole-screen software frame (786,432 pixels, 75 ms in the model), which the other client's next frame
  refused again.
T23 model (`TABLE t23hw anim3d-foreign-gl`): a glyph typed every 50 ms beside a windowed GL program at 30
frames a second (10 ms of requests a frame, a 1 ms copy): with round 3's kernel 39 of 40 glyphs were not on
the screen 2 s later (473 of 474 frames refused); with round 4's, the worst glyph took 16.7 ms and the average
10.3 ms (33 of 73 frames refused, each retried at the next refresh). Before the desktop's batch fix, round 4's
kernel still left 32 of 40 glyphs unshown (`build/codex/anim3d-logs/r4/fgl1.log`). In this model the desktop
presents through batches (T23 profile), so the row-present path of the kernel change is not exercised here
(`refused_cpu=0`); `tests/host/fbdev_test.c` tests it.

**Item 7: the fault and yield rows.** Unchanged in the code; why:
- When the 3D path is lost after the image moved (a fault quarantines the engine; a game's OPEN takes the
  device), the frame still has to show the scene correctly: the CPU draws the image at its place in that
  frame (`desk_present_now`, about 700,000 pixels at the third frame of a maximised close: 40.9 ms in the
  fault row, 33.8 ms in the yield row) and the next frame commits the scene behind (28.0 / 29.0 ms).
- Neither fits a refresh: on the T23 a frame presents at most about 530,000 pixels from RAM (6.33 ns a byte
  and the RAM copy) and the CPU draws a scaled image of at most `desk_sprite_budget_px`; round 4's ring hold,
  which moves large images with the 2D engine, needs the off-screen rows that were the 3D heap during the
  motion and come back empty (a new cache epoch), so no engine path can take over mid-motion.
- Bringing it under the budget means ending the motion over two or three frames (the window removed in
  bands, or the motion continued without an image while the commit is presented in slices): the window
  would be half removed on the screen for a frame, which fx-deskopen's rule forbids (a window is never on the
  screen half drawn; the commit is one frame). Decision 4 in 16.12.
- Windows and X do not avoid it either: after a DirectDraw surface loss the program redraws everything once
  its memory is restored (Microsoft, `IDirectDrawSurface7::Restore`), and after a GPU hang Windows resets the
  GPU and redraws the whole desktop, with a visible flicker (Microsoft, timeout detection and recovery);
  Windows 98 itself never draws a window animation with the 3D engine. Both events are exceptional.

**Side finding (not this round's subject, not investigated).** In the model, a window whose surface already
has the maximised content's size (1018x685) and whose frame extends past the screen's right edge, maximised
through the 3D engine, ends with a wrong border pixel (scanout 1,24); the same with round 3's plane use and
synchronous frames. A window of that size placed at the maximised frame and maximised without a motion shows
a wrong pixel in its caption (968,32) with no 3D work at all. The scroll row therefore uses the 800x600
surface.

### 16.12 Decisions for the lead (round 4)

1. **Resident strips against the 2D caches.** On the T23 the 3D client takes the whole off-screen memory, so
   while a maximised window's strips are resident the wallpaper and window-content caches do not exist.
   Eviction gives the moves their memory back at once, but not the caches' contents: a window raised over the
   maximised one and dragged shows a 41.9 ms first frame against round 2's 30.4 ms (average +0.14 ms, worst
   input-to-frame +14.5 ms); menus and scrolling are unchanged. "No 2D operation slower than round 2" is not
   met for that first frame. Options: (a) accept; (b) resident strips only from the press of a maximised
   window's close or minimise button to its release (the 2D caches intact; with item 5's immediate
   preparation the close then starts 18.5 ms after the click when the press lasted 100 ms, while a keyboard,
   taskbar or program close starts cold, about 103 ms); (c) a smaller 3D reservation for the desktop's client
   (its front plane and 3 MB of strips: about 1.8 MB of rows left to the 2D caches; a kernel change of the
   off-screen hand-over).
2. **Windowed GL clients pay one claim entry a frame** (item 6: their swap gives the engine back). Accept, or
   keep it for clients whose swap rate is high (none measured on the trial machine).
3. **The desktop's refused batches** are now retried with their damage instead of a whole-screen recovery
   frame. This touches every refused batch, not only those behind a GL window: confirm.
4. **Fault and yield after the image moved**: two frames over the budget (41/28 ms and 34/29 ms in the model),
   or the window removed over two or three frames against fx-deskopen's one-frame commit.

### 16.13 Round 5 (lead decisions of 2026-11-22 21:25)

The lead asked for a smaller reservation of the desktop's 3D client so the 2D caches keep their memory
(item 1), accepted the windowed GL clients' one engine re-entry a frame if their frame rate drops by less
than 2 % (2), confirmed the retried refused batches (3) and the two long fault/yield frames (4), and asked for
the cause and fix of the maximise defect of 16.11 (5) and an event wait in `test_shell_launcher` (6).
Evidence: `docs/validation/fx-anim3d.md`, "Round 5"; kernel amendment: [mesa-drm-port, round 5](mesa-drm-port.md).

**Sources (researched 2026-11-22).**
- xf86-video-savage 2.3.9 `src/savage_accel.c` 1281-1500 `SavageInitAccel` (`build/downloads/batch2/src` of the
  main checkout): with DRI the X driver lays out the front buffer, then `textureSize = videoRambytes - 4096
  (cursor) - cobSize - front - back - depth - 0x200000`, the back and depth buffers and the texture heap at the
  top of video memory, and gives EXA everything below them (`EXAendfb = backOffset`): a fixed 2 MiB of pixmap
  memory beside the DRI buffers ("Try for front, back, depth, and two framebuffers worth of pixmap cache").
  CiukiOS shares the off-screen memory the same way, with the 2D part computed from the caches the desktop
  really places instead of a constant.
- Mesa 7.11.2 `drivers/dri/savage/savage_xmesa.c` 600-640 `savageCreateBuffer` (a single-buffered visual gets the
  front renderbuffer only) and 985-997 `savageFillInModes(..., backOffset != depthOffset)` with its
  `back_buffer_modes {GLX_NONE, GLX_SWAP_UNDEFINED_OML}` (single-buffered modes are offered); 394-403 the card
  heap through `driCreateTextureHeap(i, imesa, textureSize[i], 11, SAVAGE_NR_TEX_REGIONS, ...)`.
- Mesa 7.11.2 `drivers/dri/common/texmem.c` 683-710 `driCreateTextureHeap` (the heap's granularity is
  `2^driLog2((size - 1) / nr_regions)`, at least `2^alignmentShift`, its size rounded down to it; 16 regions:
  `SAVAGE_NR_TEX_REGIONS`, Linux `savage_drm.h` 50) and 825-1035 `fill_in_maximums`, `get_max_size`,
  `driCalculateMaxTextureLevels` (a size is offered when one full mip chain of it fits each texture unit).
- Linux v6.1 `drivers/gpu/drm/savage/savage_bci.c` 690-720 `savage_do_init_bci` (`third_party/linux-savage-drm`):
  the front, back and depth offsets are taken as given; nothing requires distinct planes.
- xorg-server 1.7.7 `exa/exa_offscreen.c` (as in 16.11) for the 2D areas.
- The repository's T23 bus model for register costs: `docs/validation/fx-savagecob.md` section 4 (1 us an
  uncached status/register read, 0.45 us a BCI write), as `docs/validation/fx-q3cpu.md` uses it.

**Item 1: the 2D path keeps its rows.**
- **The rows the 2D path needs** (`compositor.c desk_accel_keep_rows`), while a maximised window's strips are
  resident: the window caches `vram_check` places (front-most windows, `DESK_VRAM_ENTRIES - 1` slots) except
  the maximised window's own (its image is the strips), a banded move's largest staging (`accel_backend.c
  band_area`, the first move's timed copy: 2 x `DESK_ACCEL_CALIBRATE_ROWS` = 128 rows) and the keyed WRITE
  command row. Not the wallpaper: a maximised window covers the work area, so no wallpaper pixel shows while
  its strips are resident; not page 1 (a move that wants a flip evicts the device). The T23 model's scene with
  a 400x300 window behind the maximised one needs 428 rows (1,753,088 bytes: "about 1.8 MB").
- **The kernel's partial hand-over.** The desktop's QUERY and OPEN name those rows (abi.h: `resource` of
  `CIUKI_DRM_DESKTOP_TOKEN`'s QUERY/OPEN). `savage2d_cache_transfer` keeps the first rows of the off-screen area
  as the 2D owner's claim (their contents and write proof stay; OFFSCREEN, the write-combined alias and every
  engine bound end at them), and the 3D owner claims, maps and lays out the client only after them
  (`savage3d_owner.c keep_base`, `reserve_heap`, `claim_heap`, `mesa_open`). The return grows the 2D claim back
  without proving the kept rows again. Every other client takes the whole heap as before.
- **One colour plane for the desktop's client.** With three planes the client needs 2,696 rows beside 24
  strips, so the 2D path could keep only 327: the T23 scene above (428) would never have resident strips. The
  desktop draws only into its front plane and copies boxes of it to the screen, so it now uses a
  single-buffered visual (`sdk/mesa/compositor.c`, Mesa's `GLX_NONE` back-buffer mode) and the kernel gives its
  client no back plane: the back offset names the front plane (`mesa_drm.c config_valid` accepts exactly that
  alias, `draw_planes` names the front plane first, `mesa_plane_use` treats the alias's BACK as the front plane,
  so lazy zeroing stays exact: a swap's back read zeroes the stale pages before its covered front write marks
  them clean) and the depth plane follows the front plane. The card texture heap at 1024x768x32 grows from
  4,485,120 to 7,639,040 bytes; beside 428 kept rows 5,885,952 remain.
- **Strips that do not fit are not loaded.** The device for resident strips opens only when the layout after
  the rows the 2D path needs still holds the strips and at least `CM_COMP_HEAP_MIN` (3 MiB: the smallest card
  heap whose context still offers 512-texel textures; below it Mesa's `driCalculateMaxTextureLevels`, with the
  heap's 256 KiB granularity, offers 256 and `cm_comp_open` refuses; the real-Mesa replay checks both sides).
  Otherwise `[desktop] anim3d resident nofit keep_rows= texture= need= count=`, no device, and that window's
  close opens the device with the whole heap at the click (cold). A motion's own OPEN keeps the rows too when
  its strips fit after them.
- **No eviction for 2D work beside a device that keeps rows.** A move evicts it only when it wants page 1
  (`compositor.c move_wants_flip`); the focus moving to a window that is not maximised keeps it. The strips of
  the window that lost the focus stay without loading (`anim3d.c sticky`: the window still maximised, unchanged
  and on the screen; whatever the other windows change of it marks strips stale through the RAM frame), so its
  close, also from the taskbar or the keyboard, starts at once; when it takes the focus again it is prepared
  at once (no quiet time). Nothing loads while the Start menu is open (round 4 loaded strips under it after
  100 ms; a program closing itself meanwhile would have shown the menu's pixels).
- **Unchanged strips are not uploaded again.** A stale strip is uploaded again only when its texels changed
  (`anim3d.c strip_hash`: the uploaded rows and columns without the top byte, two 32-bit multiplicative lanes,
  kept with each upload): after a menu, a raise or a focus round trip the texels are usually as loaded. A
  motion hashes only strips that have a hash (cold motions pay nothing); the model prices it at 2 ns a byte
  (0.26 ms a strip against about 1.9 ms an upload).
- **The comparison's phase.** Rounds 2-4 compared one drag each, started wherever the setup's virtual time
  ended; the setups differ, so the drags started at different refresh phases (round 5's 3.0 ms earlier), and the
  beam-raced copy schedule moved the worst input-to-frame time by up to 3 ms either way. Every configuration's
  press is now at the same phase, and rounds 2 and 5 are compared over eight phases.

Measured on the T23 model (`TABLE t23hw anim3d-*`, every frame checked against the software scene):

| 2D work over the maximised window | round 2 | round 4 | round 5 |
| --- | --- | --- | --- |
| drag of a raised 400x300 window, 2 s: worst / average frame, worst input to frame | 30.43 / 4.86 ms, 45.5 ms | 41.87 / 4.87 ms, 43.2 ms | **30.17 / 4.85 ms, 45.5 ms** |
| the same over eight input phases: worst input to frame, mean / max | 39.53 / 45.5 ms | | **39.52 / 45.5 ms**, no phase worse in any measure |
| the raise of the maximised window after the drag (refocus) | 167.48 ms | 167.25 ms | **166.93 ms** |
| tearing, evictions, strips resident after | 0, 0, - | 0, 1, yes | **0, 0, yes** (428 rows kept) |
| Start menu opened/closed 10 times / content scrolled 40 times | 23.93 / 157.00 ms | 23.83 / 156.24 ms | **23.84 / 156.47 ms** |

| maximised close or minimise | round 4 | round 5 |
| --- | --- | --- |
| focused, beside the 400x300 window (428 rows kept) | 18,470 / 19,142 us | 18,470 / 19,142 us, `resident=24/24` |
| right after its 3D open (0 / 50 / 100 ms) | 19,701 / 18,470 / 18,470 us | 19,701 / 18,470 / 18,470 us |
| unfocused, 0 / 100 / 200 ms after the press that focuses it | 103,050 / 18,470 / 18,470 us | **97,009** / 18,470 / 18,470 us |
| with an 800x600 and a 640x500 window behind (1,228 rows needed: strips do not fit) | - | 91,281 us cold, every frame within a refresh |

The close at the very press reloads every strip: the screen then shows the window's border in the inactive
style, and that border runs through every strip (the hashes match none). Every frame of every motion stays
within a refresh except the accepted fault and yield frames.

**Item 2: windowed GL clients' re-entry a frame.** Counted from the code: the release after a windowed swap
(`savage3d_mesa_sync`: `savage2d_drm_finish`, then `mesa_restore_state`: 7 BCI words of the shared descriptors
with their completion wait, five halfword-pair readbacks, the tile and power restores) and the next request's
entry (`mesa_queue` setup: `save_state`'s twelve register reads, `power_on`) are about 32 register reads and 10
writes: about 36.5 us on the T23 bus model (1 us a read, 0.45 us a write). A windowed GL program at 30 frames a
second (the model's GL client) loses 0.11 % of its frame rate, at 60 frames 0.22 %; the 2 % limit would need
frames shorter than about 1.8 ms (550 frames a second), which no windowed program reaches on the SuperSavage.
Accepted under the lead's rule; no change.

**Items 3 and 4:** confirmed by the lead; unchanged.

**Item 5: the maximise defect.** Cause: an opening motion's image is the window drawn alone over the frozen
screen (`compositor.c desk_sprite_take`), and its rounded top corners blend with that underlay
(`frame_border`: strips of radius + 1 by radius pixels). Where the old window already covered the new frame's
corners (a window at the work area's origin, or one whose surface already has the maximised content's size),
the underlay was the window's own old corner blend, so the image blended the corner twice, and the 3D path's
exact last frame showed it (the commit presents only what that image does not cover): scanout 1,24 got 7c8b98,
expected 9facb6. Fix: those corner strips of the scratch are composed first as the scene without the window
(`prestage_skip`, as the scene staged behind a window). And a maximise whose box does not change (the frame
already the work area) takes no 3D motion (`client.c`: nothing grows, no strips to upload; the CPU path commits
it, 9 frames within a refresh). Tests: `anim3d-maximise-at-origin` (900x600 at the origin, through the 3D
engine: fails without the fix with exactly the pixel above), `anim3d-maximise-full-surface` and
`-past-edge` (1018x685), and the same without window animations. Round 4's caption pixel (968,32) without a
motion was not reproduced with round 5's code in either path. The interaction golden `minimize-outline`
(`tests/host/desktop/interaction-goldens.json`) changes with the fix: that frame is taken during a minimise
that interrupts an unmaximise, so the screen still shows the unmaximise's image, whose rounded corners (four
pixels: 162,290; 163,290; 162,291; 435,290) were light remnants of the maximised window (7ab2d4, 74a2c0) beside
the dark wallpaper (2b4a63); they are now the wallpaper and the border's blend with it (3b576f). With the fix
disabled the frame hashes to the old golden.

**Item 6:** `tests/host/desktop/media_worker_test.h media_retry_collect` waited 3000 polls of 1 ms for the media
worker; it now waits on the worker's own completion event (its `desk_wake` publication, a test hook signalling a
condition variable, the predicate checked under the hook's mutex so no wakeup is lost), bounded at 120 s.

### 16.14 Decisions for the lead (round 5)

1. **One colour plane for the desktop's 3D client** (item 1): the kernel verifier now accepts a back offset
   equal to the front offset (`mesa_drm.c config_valid`), only in layouts the kernel builds (the desktop's
   token). Without it the 2D path keeps at most 327 rows beside resident strips at 1024x768x32 on 16 MiB, and the
   T23 scene of the comparison (428 rows) would lose its resident strips (close 18.5 -> 91-103 ms). Confirm.
2. **Strips kept for a maximised window without the focus** while it stays on the screen unchanged and the 2D
   path has its rows: the device stays (no loads) until it is closed, minimised, changed or the 2D path needs
   more rows; its close from the taskbar starts at once. Confirm, or keep round 4's rule (the device closes when
   the window loses the focus; the caches stay either way).
3. **The strip content hash** (a 64-bit hash, a false match about once in 2^64 comparisons, would show one strip
   of old pixels for one motion): accept, or always reload stale strips.

### 16.15 Native Mesa limits and the backend name (fx-d3dsav round 5, 2026-11-23)

Two host checks failed after this lane's merge and were fixed under fx-d3dsav round 5 (lead decision of
2026-11-23 02:20 item 2; `direct3d-savage-qualification.md` 8.2):

- The desktop's Mesa runs on the desktop's main thread, whose stack is 1 MiB; the native static Mesa was
  built with upstream's POSIX `MAX_WIDTH` 16384 (swrast frames up to 327,980 bytes). Native SDK builds now take
  Mesa's own Windows limits (`sdk/mesa/compat/sdk_limits.h`: `MAX_WIDTH` 4096, swrast frames over 4 KiB
  510,184 bytes together, largest 82,220), and `test_mesa_sdk` allows `build_desktop.py` as the one native
  user, with that reason. The desktop client's sizes (at most 2048) are below the new limit.
- `desk_gpu_mesa.name` is `"mesa"` (was `"mesa-savage"`): generic desktop code names no family (DM12); the
  Savage-only registry above it is unchanged.
- On the merge with the integration line (fx-d3dsav round 13) `test_mesa_sdk` keeps both checks of the
  desktop exception: fx-redsd's structural conditions (desktop target only, `compositor.h`/`driver.h` only, UI
  thread only, the reviewed GL entry points, its coarse half-stack fallback chain) and fx-d3dsav round 6's
  measured stack budget (`tests/host/stack_budget.py`, `direct3d-savage-qualification.md` 9.2).

## 17. Every frame on time on the trial machine (fx-animsmooth, 2026-11-23)

Directive `docs/directives/fx-animsmooth.md`. Owner on the trial machine (upd12p): folder and window
open and close animations are still not smooth. Evidence and figures: `docs/validation/fx-animsmooth.md`.

### 17.1 What the trial records show (boot 65, private log read in place)

Twenty-two `[desktop] animate` records (opens, closes, sheets). Attributed from their own fields (per
frame: `composite_us`, `present_us`, `cpu_us` over `frames`; wall time `ms` over `frames`):

| class | records | wall a frame | desktop CPU a frame | composite + present a frame | staging (`hold_us`) | end wait (`extend_ms`) | path |
| --- | --- | --- | --- | --- | --- | --- | --- |
| opens of starting programs (Quake III console, Worms and StarCraft message boxes, Files, Calculator, StarCraft setup) | 12 | 16.3-37.8 ms | 11.6-16.5 ms | 3.7-12.3 ms | 12-93 ms | 0-233 ms | cpu |
| closes (Files, Calculator, StarCraft setup) | 5 | 17.5-42.0 ms | 11.8-17.4 ms | 4.0-11.0 ms | 27-153 ms | 111-264 ms | cpu, blit |
| sheets (StarCraft licence dialog) | 6 | 18.5-24.0 ms | 12.3-18.2 ms | 5.8-9.3 ms | 12-83 ms | 0-268 ms | cpu, blit |

- **Wall time well above the desktop's own CPU time** (by 2-26 ms a frame) during opens of programs that
  are still starting: the program gets the focus as its first window appears, its threads move to the
  foreground level 7 + 2 = 9, which is the compositor's own level (`P_INTERACTIVE`, `SCHED_FOREGROUND`),
  so the two share the CPU round robin (`tests/host/scheduler_priorities_test.c` reproduces it: a 9 ms
  frame beside a busy focused thread takes 19 ms). The Quake III open (line 1551) ran while Quake III loaded:
  26 fps, gaps of 40 ms; the StarCraft setup's close (19366) while StarCraft started: 23 fps, gaps of 57 ms.
- **Work inside the frames that was not prepared**: every open composed the window it was about to show
  again into the hold's `next` in slices (`hold_us` 12-93 ms), although its image is that window drawn alone;
  the slices fell behind and the motion waited at its end (`extend_ms` up to 233) and committed in 4-37 ms.
  Every close staged the scene behind the window in its frames: the image stood still 5-12 refreshes
  (`held_frames`) and Files' closes reached the 250 ms bound, after which one frame staged the rest
  (`frame_max_us` 52-67 ms). `prestaged_px=0` in every record: the scene behind was staged ahead only for the
  3D path's candidate.
- **The 3D path was never used** (`gpu_frames=0`): `[desktop] anim3d calibrate box=547x478 ... open_us=218000
  probe_us=5000 fill_ps=18549 rate_ps=31549 load_us=11000 upload_ps_b=83923`, taken while Quake III loaded
  (the kernel's own record of that strip's transfer: `[3d] mesa cost ... transfer_us=868`), once for the session;
  every large close then predicted a start of 551-585 ms (`gpu=start`) and took round 4's ring hold. The GL
  games' software fallback (`[gl] path=mmx-sse1 reason=target_unqualified`, fx-glqual) does not concern the
  desktop's own client: its OPEN went through (`[3d] mesa open ... agp=desktop`).
- **Every duration the frame budgets learn from is read with a 1 ms clock**: CiukiOS's CLOCK_MONOTONIC
  counts the kernel's millisecond ticks (`proc/clock.c file_clock_now`; `sdk/libciuki/time.c`: "all three
  clocks use 1 ms accounting"), and the desktop times its frames, slices, image rate, 3D probe and beam
  phase with it (every figure of the records is a multiple of 1000 us). The T23 model used a nanosecond
  clock.
- **Frames planned to the edge**: the CPU image may take 15/16 of a refresh and the slices 13/16, with
  nothing left for device-level work (a starting program's PIO reads in the level-24 device worker, SMIs of
  about 2 ms, `[kernel] smi ... max_us=2087`).
- The animation frames themselves wait for no retrace (the image goes as the kernel's row present; the
  ring's copies use markers): no double wait was found in the model (`wait_us` 0-24 us a motion); the new
  record measures it on the machine.

### 17.2 Sources (researched 2026-11-23)

- Linux timekeeping: "Clock sources, Clock events, sched_clock() and delay timers"
  (<https://docs.kernel.org/timers/timekeeping.html>): the clock source's cycles since the last update are
  scaled (mult, shift) onto the tick-based time; the TSC "can be marked unstable" when cpufreq changes it
  without `constant_tsc` (the Pentium III-M's SpeedStep).
- Microsoft Learn, "Acquiring high-resolution time stamps"
  (<https://learn.microsoft.com/windows/win32/sysinfo/acquiring-high-resolution-time-stamps>) and
  `QueryPerformanceCounter` ("a high resolution (<1us) time stamp that can be used for time-interval
  measurements"): intervals are measured with a sub-microsecond counter, not the 10-16 ms interrupt time.
- Microsoft Learn, "Multimedia Class Scheduler Service"
  (<https://learn.microsoft.com/windows/win32/procthread/multimedia-class-scheduler-service>): time-critical
  work registers with MMCSS for "prioritized access to CPU resources"; "Window Manager" is one of its default
  tasks.
- KWin, "Use real-time scheduling policy for kwin_wayland" (<https://commits.kde.org/kwin/7c8003f7f6212ccad7de652943f94d501365d30f>;
  Martin Gräßlin, "KWin/Wayland goes real time", <https://blog.martin-graesslin.com/blog/2017/09/kwinwayland-goes-real-time/>):
  the compositor runs SCHED_RR at the lowest real-time priority, above every ordinary application.
- CiukiOS's own precedents: the raw-input reader at `SCHED_HIGH` for 20 ticks after input (`task.c
  task_input_raw`, fx-nsresponsive) and LOGON_UI in the high class (section 13.1).
- newlib `malloc` returns a freed top chunk to the system with a negative `sbrk` (newlib manual, `mallopt`
  M_TRIM_THRESHOLD, <https://sourceware.org/newlib/libc.html#mallinfo>); CiukiOS's `ua_brk` zeroes every page
  a heap growth publishes (`proc/uaddr.c`: "Fresh pages were zeroed before publication").

### 17.3 What changed

1. **A sub-millisecond desktop clock** (`apps/desktop/precise_clock.h`, `desktop.c monotonic`): on the
   desktop's loop thread every reading is the coarse millisecond plus the time-stamp counter's cycles,
   free-running from an anchor and kept inside what the coarse clock proves (never before the current step,
   never at the next one, at a step's first read never more than the cycles since the previous read past
   that tick), the cycle rate calibrated against the coarse clock over 0.5 s windows whose ends are tight
   reads (a SpeedStep step is taken at once). Other threads keep the coarse clock. The record's
   `clock_mhz` shows the calibrated rate (0: still the 1 ms clock).
2. **The compositor's frame boost** (kernel; abi.h `CIUKI_PRIORITY_FRAME`, operation 2 of call 104, value
   1..`CIUKI_PRIORITY_FRAME_MAX_MS` (100) milliseconds, 0 ends it): the session compositor's own thread (the
   system compositor class) runs at `SCHED_HIGH` (13) for that long; `task.c task_frame_boost` keeps it in
   its own field and timer (kind 3), so the focus changes an open or close makes do not end it, refreshed and
   never additive like the raw-input boost. The desktop asks for 50 ms every 20 ms while a motion or its hold
   runs, at most 600 ms from the click and never while another program leases the display, and ends it when
   the motion ends (`client.c desk_animation_boost`); a refusal (an older kernel, a desktop that is not the
   session compositor) is not asked again. Device workers (24) still preempt it.
3. **Prepared before the first frame.**
   - Opens and sheets on the CPU path (`compositor.c desk_hold_cpu_cover`, `hold_take_image`): the hold's
     `next` takes the window from its image (the window drawn alone at its frame) over the part of the frame
     no window or bar covers, except the rounded top corners (they blend with the window's own shadow in the
     scene, not in the image); the motion ends with one exact frame of the image at its frame (`client.c`,
     `final_cpu`, as the 3D path's `desk_anim3d_final`), and the commit copies and presents only the rest
     (the shadow, the corners, what covers the frame, the window's paints during the motion). The hold keeps
     no off-screen rows. A capped open (a large window whose image cannot reach full size within a frame)
     takes the window from the image too (`desk_hold_prefill`) and keeps its off-screen rows: the image's part
     is written there in the click's turn, and its commit is engine copies as before.
   - What the image does not show is still staged. The covered window's own paints are compared with its
     image row by row (`desk_client_damage`; equal: nothing to do; different: a change, staged and presented
     with the commit). Other damage over the covered part is skipped only when it is exactly the window's own
     appearance (`cover_appearance`: its outer box, the window shown, or one of its caption parts, its restyle)
     while the desktop draws its frame as when the image was taken (`frame_style_key`: title, icon, buttons and
     their hover, activation, alert, shade, maximised); everything else (a menu or tooltip over it, another
     window, a restyle to another state) is a change, and a part once a change stays one. Built-in windows (their
     content is the desktop's own drawing, a Run box's caret) keep the slices. An open that ends before its exact
     last frame was shown (a drag across it, the magnifier, `desk_animation_finish`, frames refused 250 ms)
     commits its whole box from `next`. (Found by `test_window_model`'s randomized sequences and
     `test_interaction`; the harness `anim_open_paints` rows paint in the open's turn and mid-motion.)
   - Closes and minimises on every path: the scene behind the focused animated window is staged ahead in idle
     turns (`prestage_candidate`: the 3D candidate, else the focused window that animated open), re-staged
     after 50 ms of quiet when the scene behind changes, and adopted by the CPU's sprite hold and round 4's
     ring hold too (`desk_hold_adopt_prestage`; a ring hold writes the staged parts to its off-screen rows in
     the click's turn). A window that is still in the scene at the hold's first frame (a close refused) has
     its box staged again.
   - A hold with off-screen rows re-stages only the damaged parts, not whole rows (a ring hold, a prefilled
     open): the parts are written as they are staged and their rows marked not clean until then.
   - The motions' screen-sized buffers (a hold's `next`, the scene staged ahead, the image's scratch frame)
     come from a pool of two kept for the next motion: no heap growth and zero-fill of 3 MiB in a click's turn,
     no trim in a commit frame.
4. **A margin for what no plan sees**: a motion whose whole path does not fit keeps its largest image within
   14/16 of a refresh (`DESK_SPRITE_CPU_FRAME_NS`, `desk_sprite_cap_px`, `desk_ring_first_px`); a path that
   fits whole and the 3D path's engine-bound frames keep 15/16.
5. **The 3D calibration taken again** (`anim3d.c`, `DESK_GPU_CAL_SAMPLES` 3, `DESK_GPU_CAL_AGAIN_NS` 30 s):
   each rate (fill, strip upload, OPEN) is the best of the samples, as load only ever adds time; never over
   the resident strips' device.
6. **Records**: `[desktop] animate-time` after each `[desktop] animate` (a write of its own: one console write
   carries at most 1024 bytes, `devnodes.c device_write`), and the calibration's `sample=`,
   `sample_open_us=`, `sample_upload_ps_b=` (section 17.5).

### 17.4 Measurements (host T23 model, `deskaccel_test.c` `animsmooth`, every frame checked against the software scene)

The logged cases replayed (`DESKACCEL_ONLY=animsmooth`), on the calibrated T23 profile with write-combined
off-screen rows, under the trial's conditions: the turn's own work before each frame (1.5 ms), device-level
bursts (1.5 ms every 15 ms), the starting program at the compositor's level (10 ms of every 20 ms unless the
boost is granted); the code before this lane with the 1 ms clock. Before / after (frames, fps, longest frame):

| case | before | after (boost granted) | after, kernel refusing the boost |
| --- | --- | --- | --- |
| open Quake III console 547x478 | 12 / 41 / 36.0 ms, extend 27 | 14 / 64 / 12.7 ms | 11 / 46 / 24.2 ms |
| open message box 342x177 | 13 / 64 / 13.0 ms | 14 / 64 / 4.1 ms | 14 / 63 / 13.6 ms |
| open Files 766x550 | 16 / 49 / 23.0 ms, extend 86, cap 599 | 13 / 63 / 14.7 ms, cap 854 | 12 / 54 / 20.9 ms |
| close Files (ring) | 19 / 55 / 20.0 ms, extend 118, held 7 | 14 / 63 / 14.4 ms, held 1 | 13 / 58 / 18.8 ms |
| open Calculator 445x327 | 12 / 54 / 19.0 ms | 14 / 64 / 7.7 ms | 14 / 61 / 17.7 ms |
| close Calculator | 12 / 58 / 20.0 ms | 13 / 64 / 8.1 ms | 13 / 59 / 13.4 ms |
| open StarCraft setup 603x461 | 14 / 50 / 25.0 ms, extend 46 | 14 / 64 / 13.4 ms | 10 / 48 / 24.2 ms |
| close StarCraft setup | 16 / 56 / 22.0 ms, extend 69, held 4 | 13 / 63 / 13.9 ms | 13 / 59 / 18.7 ms |
| open message box 426x127 | 13 / 64 / 13.0 ms | 14 / 64 / 3.8 ms | 14 / 63 / 13.3 ms |
| licence sheet 448x329 | 9 / 54 / 21.0 ms, extend 13 | 9 / 67 / 7.4 ms | 9 / 56 / 7.9 ms |

The before column reproduces the trial's pattern (frames of 19-36 ms, ends waiting for slices, held closing
images, caps 449-599 where the machine measured 350-631); the machine's longer extends and the 59-76 ms
frames need longer contention than this model's (the Worms message boxes: the program kept the CD-ROM busy).
Without contention (the counted work alone) the opens' staging fell from 26-58 ms to 0.5-1.6 ms and their
commits from 6.8-12 ms to 0.9-1.8 ms (`TABLE animsmooth ... model`). The calibration under load
(`SMOOTH_CALIBRATION=1`): the first sample 2.56 times slow gives 31,990 ps a pixel (the trial: 31,549);
before, it stays for the session and a maximised close takes no image (`gpu=slow`, 46 fps); after, the second
sample brings 20,164 ps and the close moves through the 3D engine (14 frames, 62 fps, 16.5 ms).

### 17.5 Records the trial machine shows

`[desktop] animate-time kind= frames= busy_us= stage_us= stage_max_us= sprite_us= sprite_max_us= wait_us=
late= worst_us=c/p/s/i/w prep_us= boost= clock_mhz=`: the frames' own wall time (the span less it is the time
between frames), the staging inside frames, the image's scaling and present (part of composite and present),
retrace, beam, flip and marker waits, frames longer than a refresh, the longest frame's composite / present /
staging / image / waits, the click's turn, the frame boost granted, the clock's calibrated rate. With the
sub-millisecond clock every figure of `[desktop] animate` and this line is exact to tens of microseconds.

### 17.6 Limits

- Device-level work (PIO disk and CD-ROM reads in the level-24 device worker, SMIs) still preempts the
  compositor; a program reading its CD while its message box opens (the Worms records) can still stretch a
  frame. Bus-master DMA for the IDE channels would remove most of it (not this lane).
- The image's row presents are not synchronised with the beam (they never wait for a retrace, so there is no
  double wait; a top-down present of up to 1024 pixels a row at 25 ns a pixel is slower than the beam's 20.7 us
  a line, so a retrace start would not keep it ahead either). No tearing was reported on the trial machine.
- A restore out of the taskbar button and a maximise keep their slices (their image is not the window at its
  frame, or their hold covers the path from the button), and so do built-in windows' opens.
- The pool keeps up to two 3 MiB buffers (1024x768x32) after the first motion.

## 18. The boost from the motion's start (fx-animprep, 2026-12-01)

Trial machine, update upd12z, boot 99 (private log read in place): the owner's Files open took 925 ms from the click
to the window, 226 ms of them in the present, and the open's preparation took 206 ms (`prep_us`) for a 776x557 window.
The preparation (the image, the hold and its staging; for this box the hold kept its rows in video memory and
uploaded the window image there with the CPU-replayed WRITE, 128 ns a pixel, about 55 ms) ran at the desktop's
ordinary priority while the new Files process was still starting at the same level. Section 17.3 asks for the frame
boost only after that preparation (`desk_animation_boost`, the first motion turn).

- **What changed.** `client.c animation_start_held` asks for the boost when the motion starts (`animation_boost_click`,
  same rate limit and refusal handling as `desk_animation_boost`), so the preparation itself runs at `SCHED_HIGH`. A
  start that runs no motion leaves the boost to the next turn's `desk_animation_boost`, which ends it.
- **Considered and not taken in this round.** Committing such an open as rows instead of the video-memory hold
  (no upload in the first turn): in the host twin (`deskaccel_test.c` `animsmooth`, case `open-files-766x550`) the
  commit then presents 1.7 MB through the CPU in one frame (21.7 ms against 8.4 ms, the refresh missed). The upload
  in slices during the motion is a later round. Notes for it: the rows presented within a refresh, the motion
  frames' spare time (about 40 ms over a 13-frame open in the twin), and the rest of the image presented as rows at
  the commit.
- **Verification.** `tests.host.desktop.test_deskaccel` (9 tests, every animsmooth case on time),
  `test_deskopen`, `test_desktop`; the trial record `prep_us` of the next Files open is the measure.

## fx-animhw2: completion work after the decoration ends

Research checked on 2026-12-03: Microsoft's [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
specifies caption motion; [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo)
specifies the animation preference. Neither specifies a frame count or makes a
synchronous presenter interruptible. The supplied Windows 98 Resource Kit,
`wrkc28_4.htm:37–55` and `wrkc28_8.htm:73–94`, describes background shell
threads and the DIB engine/minidriver division. The preserved upstream
[Savage 2.3.9](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2)
`src/savage_exa.c:352–459` requires queue admission for copies and synchronization
before CPU uploads; these requirements remain. Online retrieval of the upstream
archive and source mirrors was unavailable; the repository copy was read.

Repository inspection found that the ordinary redraw after a motion ended
called `hold_commit` or `hold_commit_sprite`, both of which drained staging and
uploads without a budget. A late client repaint could therefore turn the final
frame into a whole-window composition. The drain was also absent from
`frame_stage_ns`, so the worst-frame stage breakdown could not explain it.

The ordinary end-of-motion path must continue bounded offscreen staging, keep
the frozen region unpublished, and commit on a separate frame after staging
and upload finish. Its elapsed staging and upload work belongs in the stage
statistics. Explicit finish/arrange retains its existing synchronous
cancellation contract. Interruption paths that drain a hold synchronously
must also account for that work. This bounds the
amount of composition entered per service slice; it does not preempt a single
adapter call, allocation, or scanline. Continuous producer invalidation and
presenter contention still require separate evidence. In particular this source
defect is not proof of the cause of the trial's 51,091 us folder commit, and it
does not explain the GL window's 24,365 us present.

A closing hold can already expose parts of its staged scene. Completion
slices must publish changes to those exposed pixels in the same frame and
reserve their copy/present work as well as composition. Only unrevealed
parts stay frozen. The original delayed-fence/replacement pixel oracle must
remain green; hiding all completion damage would leave stale pixels after
a replacement motion.

A prepared close replacing an opening's final queued GPU frame has no
closing revealed-region proof: the GPU has just overwritten the opening's
frozen image on scanout. It retains its existing immediate prepared-scene
commit; deferring it against that old frozen image is invalid. The delayed
fence/revocation/replacement battery checks both its pixels and its existing
one-refresh recovery limit. This exception does not waive limits for an
ordinary dirty closing hold with a valid revealed-region proof.

The static 320x240 replay also exposed a separate rounding/pacing defect:
near the end of easing, two samples can have the same integer geometry. The
wake policy skipped a whole refresh, passing over the next distinct pixel
and producing a 29.715 ms completed-motion gap despite sub-refresh draws.
When a sampled motion has no damage, search the next refresh for its next
distinct geometry/alpha at the poll clock's 1 ms resolution (at most 17 pure
placement probes), and wake there or at the motion's end. Do not redraw a
duplicate image, shorten the path, or relax the cadence gate. The host loop
must use the same production wake function in its no-redraw turn too; the
frozen parent's adapter retains its original wake policy.

`animate-worst`, emitted after motion completion beside `animate-time`, ties
the longest completed frame's monotonic start, wall duration, process CPU
time, longest synchronous adapter call and opcode, scene pixels, RAM-copy
bytes and scanout bytes together. These are measurements from that frame,
not maxima independently selected across the motion. Process CPU time can
include other desktop threads and is not a measurement of one blocked
thread. Timing remains active through the final commit's presenter calls.
IPC budgets remain in force while completion staging owns the held region.

## 19. Window changes without animation within the refresh (fx-animoff, 2026-12-07)

Owner decision of 2026-12-06 11:25 (directive `docs/directives/fx-animoff.md`):
with window animations off, and for the other changes shown without a motion,
no frame may compose more than the per-refresh budget (`DESK_HOLD_FRAME_NS`,
13/16 of the refresh). Before this change each of these was composed whole in
one frame (host model, 100 ns a composed pixel): a 760x520 open 52-55 ms at
1280x1024, a minimise, restore or close 47-48 ms, a maximise 74-125 ms, a raise
44-46 ms, a lost screen 79 ms (1024x768) and 131 ms (1280x1024).

### 19.1 Sources (researched 2026-12-07)

- WM_NCPAINT: "The DefWindowProc function paints the window frame."
  <https://learn.microsoft.com/en-us/windows/win32/gdi/wm-ncpaint>
- WM_PAINT: "The system sends this message when there are no other messages
  in the application's message queue." <https://learn.microsoft.com/en-us/windows/win32/gdi/wm-paint>
- The WM_PAINT Message: "The system can also send WM_NCPAINT and
  WM_ERASEBKGND messages to the window procedure before BeginPaint returns."
  <https://learn.microsoft.com/en-us/windows/win32/gdi/the-wm-paint-message>,
  <https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-erasebkgnd>,
  <https://learn.microsoft.com/en-us/windows/win32/gdi/invalidating-the-client-area>
- SetWindowPos: without SWP_NOCOPYBITS "the valid contents of the client area
  are saved and copied back into the client area"; a change of Z order
  invalidates what it uncovers. <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos>
- ShowWindow and SystemParametersInfo (SPI_SETANIMATION) say nothing about the
  order of painting. <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa>
- Windows 98 Resource Kit (`build/rskt`): no statement on repaint order;
  User.exe/User32.exe provide the user interface (`wrkc05_3.htm`), the display
  path is the DIB engine and minidriver (`wrkc24_3.htm`). Section 9.2 above
  already recorded that it has nothing on animation and paint order.

So Windows 98 with animations off shows a window that opens, is restored or
raised as its frame first (the non-client area, painted by DefWindowProc in
the same message turn as the change) and then its client area, erased and
painted when the program's queue is idle, from what the program draws; a
window that disappears leaves an invalid region that each window under it
repaints the same way. On a slow machine that is a visible top-down fill;
nothing is shown that is not either the old screen or the new scene.

### 19.2 Design

- **Debt in Windows' order** (`compositor.c desk_completion_owe_framed`): the
  change is damage as before, and what lies outside the frames of the
  windows concerned is owed (`completion_owe`) from its top row. The frame
  (outer box less client area) is composed in the change's own frame; the
  client area is paid by `completion_pay` in raster order within the budget.
  Used by animations off (`client.c animation_off`, from
  `animation_start_held`, and `desk_animate_close` for a window without an
  animation) and by the raise (`desk_stack_damage`).
- **Raster order across boxes** (`completion_ration_to`): owed boxes are
  served by their top row and nothing below the first row a box leaves
  unpaid is admitted. Round 8 served them in list order, and a narrower box
  lower down could be painted before the rows above it.
- **Raise** (`input.c desk_focus`): the whole outer box of the raised window
  is no longer damaged (also on a click into the focused window);
  `desk_stack_damage` repaints the overlaps whose order changed (the
  SetWindowPos rule), and for a window carried by the screen copy in the
  same refresh also the overlap at its old place and where the copy puts it.
  The whole-window damage had hidden a missing invalidation: the About
  window's mouse and access-key paths moved the default-button frame and
  the focus ring (`about_focus`) without damage, and the window-model fuzz
  (engine mode, run 1 step 150) found the stale button frame once a click
  no longer repainted the window. `about_set_focus` (`about_ui.inc`) now
  damages the tab strip and the command buttons when the focused control
  changes (Windows: a control that changes its look invalidates itself).
- **Moves**: a move by copy is kept unless damage added after the copy was
  planned meets what it carries (`client.c desk_move`); a window not yet
  shown (CREATE_WINDOW's cascade) damages nothing; a motion's window image
  is a copy occluder (`copy_region`) instead of dropping the copy.
- **Lost screen at rest** (`completion_repair_begin/_end`): outside a motion,
  hold, reveal, screen saver, magnifier, flip or lease, the whole screen is
  owed from row 0 and repaired as debt; the generation mark (the kernel's
  mode confirmation, `display.c display_frame_complete`) is kept over the
  strips and the frame after the repair is one present call of the whole
  output, as round 11 did after LOGON's reveal strips. During a motion or a
  hold rule 6 is kept (one whole frame).

### 19.3 Measurements (host, 100 ns a composed pixel; `deskopen_test.c` animoff-*)

| Change | HEAD 924fbebf5 | fx-animoff |
| --- | --- | --- |
| 760x520 open, 1280x1024 / 1024x768 | 52,963 / 51,795 us, 1 frame | 6 frames, max 9,500 us |
| minimise / restore | 48,265 / 47,097 us | 6 frames, max 9,533 us |
| maximise / restore from maximised | 125,184 / 73,932 us | 14 / 9 frames, max 9,541 us |
| close (desktop / program) | 47,319-48,265 us | 6 frames, max 9,539 us |
| raise of a 760x520 window | 44,729-46,076 us | 5 frames, max 9,506 us |
| drag of the focused window clicked every refresh | 12 of 12 moves without copy, 43,788 us | 12 copies, max 8,720 us |
| lost screen at rest | 78,643 / 131,072 us | 9 / 15 frames, max 9,523 us |
| stress, animations off (12 seeds) | 35-60 frames over the refresh | 0-2 over the refresh |

The stress frames still over the refresh are a drag step in the same refresh
as another window's open, close or minimise (the move's ring and the copy
are composed whole, `completion_pay`'s guaranteed quarter beside them) and
whole-window program repaints, which are composed whole as before.

### 19.4 Round 2: what a close or a minimise uncovers (ship review of c907edbca)

Sources: pixman 0.46.4 (`build/external/pixman-0.46.4/pixman/pixman-region.c`):
a region operation that cannot allocate calls `pixman_break` (`:466-474`),
which frees the region's data, sets its extents to the empty box and returns
FALSE; `pixman_region32_subtract` (`:2032`) reports it the same way. The
desktop's regions come from a fixed pool of at most 512 rectangles
(`compositor.c` `region_malloc`), so an ignored failed subtract leaves an
empty region. The Windows reading is unchanged (§19.1: WM_NCPAINT with the
change, WM_PAINT when the queue is idle).

Decisions (`compositor.c` `desk_completion_owe_framed`, `completion_ration_to`):

- The frames composed with a close or minimise (every uncovered window's)
  are priced with box arithmetic before any region is built, front-most
  first, and stop at half of `DESK_HOLD_FRAME_NS` at the debt's rate (the
  rate `completion_pay` sizes the debt's first share with). The frames left
  over are owed with the rest and painted from the top with their client
  areas. The frame of the one window an open, restore or raise names is
  always composed with the change (USER's WM_NCPAINT to that window), as in
  round 1.
- The owed region stops at 16 rectangles (half the 32-box debt list), and a
  failed subtract keeps what was owed before it. With the cost cap above
  both are defensive: the debt's rate is never below the default
  (`completion_pay`'s "dearer of the kept rate and the default", whose kept
  measurement is normalised to `DESK_COMPLETION_MEASURED_PX`), so the cost
  cap binds first in every measured case.
- The debt's boxes that begin on the same row are admitted together, as
  many rows as the share pays across the band's width (at least one row of
  each while it lasts), and the service cursor stays at the first row left
  unpaid. Round 1 painted a narrow box beside a window to its full height,
  or moved the cursor past the top of a neighbouring client area, which then
  waited for the wrap (6 refreshes).

Measured (host, 100 ns a composed pixel; `deskopen_test.c` animoff-uncover
and the review's probes):

| Change | c907edbca | Round 2 |
| --- | --- | --- |
| close / minimise of a (W-40)x(H-120) window over ten 600x420 windows, 1280x1024 | 122,285 / 120,846 us, 1 frame | 14 frames, max 9,545 us |
| the same, 1024x768 | 36,534 / 33,224 us | 8-9 frames, max 9,600 us |
| close / minimise of an 1100x700 window over two windows side by side | 7-8 frames out of order (a gap of up to 683 rows) | 0 out of order, max 9,728 us |
| the same at 400 ns a pixel (rate learnt), 1024x768 | 26,377 us, 26 frames out of order | 33 frames, max 9,420 us |
| a drag beside the minimise over ten windows | 1 move without copy, 122,285 us (1280x1024); 39,778 us (1024x768) | 12 copies, max 9,540 us |
| animations-off stress (review probe), worst frame | 54-81 ms (seeds 4, 5, 16) | 17-23 ms |

Not covered: an open, restore or raise of a large window on a slow machine.
Its own frame is composed with the change at any rate (at 400 ns a pixel the
frame of a 1100x700 window alone is 16 ms).
