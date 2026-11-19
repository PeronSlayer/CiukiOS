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
  menus' row-by-row damage.
- Win32 (v3) windows get the open zoom only when their first frame follows a
  launch; owned Win32 dialogs do not unroll as sheets (the hook is the native
  CREATE_WINDOW path).
