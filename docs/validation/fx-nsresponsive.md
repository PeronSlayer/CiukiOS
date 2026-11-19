# fx-nsresponsive: the browser never freezes the system; page context menu

Directive: `docs/directives/fx-nsresponsive.md` (owner, 2026-11-19, trial build 5aa45cc4).
Record written 2026-11-19 (host evidence only; no QEMU, no image).

## 1. What the T23 log shows (5aa45cc4, `ns-load-0920.txt`, private, read in place)

- Wikipedia main page load in NetSurf (pid 35): remote layout passes of 231, 87, 65 and 49 ms
  (`[netsurf] layout work`, 74.6 ms of the first in font measurement), box slices bounded at 9 ms
  (`box_slice_max_us=9000`), 27 fetches.
- The desktop during the session: `interact kind=menu ... interval_max_us=1010000 input_lag_max_us=244000`,
  `kind=drag ... input_lag_max_us=150000`; `not-responding ... cause=busy` twice during the load.
- Priorities (`[cpu] task=` records): NetSurf's thread `class=2 base=9` (foreground +2) beside the
  compositor `desktop#47 class=1 base=9`; `[cpu] boosts_input=40/1` during the load. Every pointer
  motion the desktop forwards gives NetSurf the +2 input boost (11) while the compositor that read it
  stays at 9: `task_input_delivered` boosts only the focused thread (`core/task.c`).
- The kernel's motion-time hardware pointer (`drivers/pointer_track.c`, fx-t31-ui) logs
  `[pointer] track moves=1` on its first move. No log under `legacy/local/physical/` has that record:
  on the T23 the desktop alone moves the pointer, at its frame rate, so the pointer lags whenever the
  desktop thread waits for the CPU.

## 2. Sources

- Windows 95 DDK, "Cursor Position and Appearance", and Windows 3.1 DDK `MoveCursor` ("called at
  mouse-interrupt time, outside of the main thread of Windows processing"), as already cited in
  `src/kernel/drivers/pointer_track.c`.
- ReactOS `win32ss/user/ntuser/input.c`, `RawInputThreadMain`:
  `KeSetPriorityThread(&PsGetCurrentThread()->Tcb, LOW_REALTIME_PRIORITY + 3);` (level 19, above
  every dynamic level 1-15): the thread that reads raw input and moves the pointer is never behind
  an application thread. https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/input.c
- Win32 priority model and the CiukiOS mapping: `docs/design/win98-class-resource-management.md` R2
  (foreground 9, input +2 for 20 ms, cap 15), `docs/directives/fx-threadprio.md`,
  `sdk/sysroot-overlay/include/ciuki/priority.h` (BELOW_NORMAL of the focused process is level 8).
- NetSurf 3.11 framebuffer front end `frontends/framebuffer/gui.c` `framebuffer_run` (schedule_run,
  then `fbtk_event` with the returned timeout); `content/handlers/html/html.c` (`html_process_data`
  parses each fetched chunk with `dom_hubbub_parser_parse_chunk`; `html_reformat` lays the whole
  document out synchronously and sets the next reformat at three times its duration, at least
  `min_reflow_period`); `content/handlers/javascript/duktape/dukky.c` `dukky_check_timeout`
  (10 s script limit). https://github.com/netsurf-browser/netsurf
- Internet Explorer 6 / Firefox context menus (items and order as listed in the directive); Windows
  keyboard: Shift+F10 and the Application (Menu) key open the shortcut menu of the selection.

## 3. Decisions and changes

1. **Raw-input reader boost (kernel).** The thread that reads the merged input queue
   (`grant_input_read`, the desktop compositor) is the system's raw-input reader
   (`task_input_reader`). Every native input enqueue (`i8042.c enqueue`, PS/2 and USB) calls
   `task_input_raw`, which raises that thread to `SCHED_RAW_INPUT` (13, `SCHED_HIGH`) for 20 ticks,
   refreshed by every event, never additive, expiring like the input boost, dropped on exit. A
   focused client's own input boost peaks at 11, so the pointer frame is no longer queued behind it.
   CiukiOS choice modelled on the ReactOS RIT (19 there; 13 here stays below the service band 16 and
   the boost cap 15, so starvation dispatch, inheritance and device service keep their precedence).
   `[cpu] boosts_input=` gains `raw_input=` (episodes).
2. **Pointer tracker evidence (desktop).** `[desktop] accel` gains `ptrack=` (`armed`, `none`,
   `sw`, `colour`, `app`, `noinput`, `off`) and `ptrack_errors=`, so the trial log says why the
   kernel tracker is not moving the pointer. Arming it on the T23 is a follow-up once that is known.
3. **Browser background step (NetSurf).** `sdk/netsurf/port/responsive.c` and patch 0060: the fetch
   pump and every scheduler callback (parse, box construction, layout, script timers) run at
   `THREAD_PRIORITY_BELOW_NORMAL` (8 when focused), the input wait, input handling and painting at
   normal (9, +2 on input). One thread, so the step changes around the work (two calls per turn,
   only on a change; a refusal stops further changes). `CIUKI_NETSURF_TURN_PRIORITY=0` is the host
   negative control.
4. **Turn costs (NetSurf).** A turn is the main loop's CPU work between two input reads.
   `[netsurf] turns count= long= max_us= phase= pump_max_us= schedule_max_us= input_max_us=
   redraw_max_us= present_max_us= lowered= raised= refused=` at exit, and the first 12 turns over
   33 ms as `[netsurf] turn long us= pump_us= schedule_us= input_us= redraw_us= present_us=`.
5. **Scripts keep the channel read.** QuickJS's interrupt handler calls the keepalive pump (at most
   every 20 ms, holds input, runs no handler), as long layouts already do.
6. **Layout stays one slice.** NetSurf's layout is a synchronous recursion over the box tree; the
   redraw, mouse tracking, script timers and object callbacks all read or change that tree, so a
   suspended layout would need every one of them deferred. The keepalive pump already does what a
   suspended layout could do safely (hold input, keep the client alive). The layout pass is
   therefore reported, not split; the pointer and other programs are protected by decisions 1 and 3.
7. **Context menu.** `sdk/netsurf/port/context_menu.c` (items) and `context_actions.inc` (actions),
   libdeskui popup, EN/IT (`sdk/netsurf/po/it.po`), Shift+F10 and the Menu key. Page: Back, Forward,
   Reload, Stop, Save Page As, Print, View Page Source, Select All, Copy (with a selection). Link:
   Open Link in New Tab / New Window, Copy Link Address, Save Link As. Image: View Image, Copy Image
   (CF_DIB on the system clipboard), Copy Image Address, Save Image As, Set as Wallpaper. Text field:
   Undo, Cut, Copy, Paste, Delete, Select All (a right click first puts the caret in the field).
   Unavailable items are greyed. Saves go through NetSurf's download (the existing Save dialog);
   View Page Source writes `Page source.txt` in the profile and opens it in a new tab.
8. **2D engine.** NetSurf already sends `DESK_SCROLL` for pans (fx-deskaccel round 3,
   `surface.c present_scrolls`); no further change in this lane (see the report's gaps).

## 4. Host measurements (2026-11-19)

Scheduler replay (`tests/host/scheduler_priorities_test.c raw_input_test`, T23 page load: focused
client CPU bound and boosted on every forwarded motion, PS/2 motion every 8 ms, 2 ms pointer frame):

| | compositor level | worst motion dispatch | worst pointer frame |
| --- | --- | --- | --- |
| before (no raw-input reader) | 9 | 10 ms | 31 ms |
| after | 13 | 0 ms | 2 ms |

Real host NetSurf, T23 model (`--ciuki-clock-scale=32`, CPU clock), `tests/host/netsurf/test_responsive.py`:

| page | turns | long | longest turn | phase | pump max | redraw max | layout max | lowered |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| generated heavy page (427 KB HTML, 1,500 CSS rules) | 52 | 12 | 526-650 ms | schedule (layout) | 1.5 ms | 14 ms | 497-611 ms | 52 (0 before) |
| www.alcybercloud.it (owner capture, 1024x600) | 37 | 4 | 199 ms | schedule | 1.6 ms | 61 ms | - | 37 |
| eduke32logs.alcybercloud.it (owner capture, 1024x600) | 60 | 7 | 420 ms | schedule | 1.8 ms | 76 ms | - | 60 |

Values vary by about 20 % between runs on the shared workstation (CPU clock).

## 5. T23 records to read on the next trial image

- `[cpu] boosts_input=... raw_input=N`: N > 0 while the mouse moves.
- `[cpu] task=desktop#NN ... effective=13 input=13` in a window with pointer motion.
- `[console] [desktop] interact kind=menu|drag ... interval_max_us= input_lag_max_us=` during a page
  load: compare with 1010000 / 244000 (5aa45cc4).
- `[console] [desktop] accel ... ptrack=<state> ptrack_errors=N` and whether `[pointer] track moves=1`
  appears.
- `[console] [netsurf] turns ...` at browser exit and the `[netsurf] turn long ...` records.
- `[cpu] task=netsurf#NN ... base=8` while a page loads (background step), `base=9` when idle.
- `[desktop] not-responding ... cause=busy` during a page load: expected only for layouts over 5 s.

## 6. Round 2: scrolling Wikipedia (T23 a92b2aa0, 2026-11-19)

Owner: "NetSurf still does not use hardware acceleration and even pages like
Wikipedia lag terribly." Log `a92b2aa0/ns-wiki-1251.txt` (private, read in
place).

### 6.1 What the log shows

- The `[cpu] top=desktop#47:633k...` sample (line 5073) was taken 23 minutes
  before NetSurf started (launch at line 6445), in the same 2 s window as
  `[desktop] interact kind=drag frames=56 ... present_us=1611000` and
  `deskaccel ... waits=55 wait_us=501764`: a drag of About, not the browser.
  About 0.5 s of that window is the Savage retrace wait
  (`savage_ddx_wait_vblank`, a polled register in the desktop's request).
  No `[cpu]` sample covers the Wikipedia scroll; the next one (line 6864,
  after it) has NetSurf at 4.3 % and the desktop at 2.8 %.
- During the scroll the browser ran six layout passes of the page
  (`pass=4..9`, 110-194 ms each). Passes 6-9 measured the same 1,043 strings
  each (`font_measures=1043 width_hits=937 measured_bytes=13061`, 23-31 ms of
  each pass).
- The desktop's stall watchdog saw no frame for 573-624 ms twice while the
  wheel turned.

### 6.2 Causes found on the host (the real front end, frame bench)

1. **Every scroll frame of a page with `position: sticky` was a full
   repaint.** fx-browser2-visual made `fb_pan` repaint the view instead of
   copying it when the document has a sticky box. Wikipedia's Vector 2022
   skin has one on every page: `.vector-sticky-pinned-container{...;
   position:sticky;top:24px;...}` (load.php `skins.vector.styles`, fetched
   2026-11-19). On the captured main page a 100 px step cost 30-70 ms of
   plotting on the T23 model and the whole 800x526 view went to the desktop
   as DAMAGE (420,800 px).
2. **Twelve to sixteen frames per wheel step.** The easing moved 3/8 of the
   remaining distance every 16 ms; each frame copies the whole view in the
   browser and on the desktop, so a 100 px step cost about 13 view copies.
3. **The moved rows were compared again.** `ciuki_browser_scroll` damaged its
   whole destination and the present compared it row by row against the
   shared surface after replaying the move there (334,000 px a frame).
4. **The 128-slot width cache** kept fewer than 128 of the about 2,200 runs
   of a Wikipedia layout, so every later pass measured them again.
5. **The 128-entry glyph cache** (libfont, per face): one size of Latin text
   in four subpixel phases needs about 280 entries, so an unchanged repaint of
   Wikipedia rendered about 330 glyphs again (`glyph_misses=328` a frame).

### 6.3 Sources

- CSS Positioned Layout 3, section 3.4: "the inset properties represent
  insets from the respective edges of the nearest scrollport"; the box is
  kept "in view within its containing block"
  (https://www.w3.org/TR/css-position-3/#stickypos-insets, WD 2025-10-07).
- Win32 `ScrollWindowEx`, `SW_SMOOTHSCROLL`: "Use the HIWORD portion of the
  flags parameter to indicate how much time, in milliseconds, the
  smooth-scrolling operation should take"
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindowex):
  smooth scrolling has a duration, not a frame count. The Windows 98
  Resource Kit (`build/rskt`) does not describe smooth scrolling.
- NetSurf 3.11 `frontends/framebuffer/gui.c` `fb_pan` (copy of what stays
  visible plus the exposed strip) and `content/handlers/html/redraw_fx.c`
  `html_fx_sticky_shift` (the shift the redraw paints with).
- fx-deskaccel round 2/3 (`docs/design/desktop-acceleration.md` items 8 and
  13): `DESK_SCROLL` is sent by NetSurf (`nsfb_surface.c` `ciuki_copy` ->
  `surface.c` `present_scrolls`) and honoured for v3 client windows
  (`client.c` `DESK_SCROLL` -> `desk_client_scroll_hint` plus damage;
  `compositor.c` `scroll_hint_plan`, rows proved against the RAM frame,
  engine copy). Checked in the code and in the frame bench model.

### 6.4 Changes

| Area | Change | Files |
| --- | --- | --- |
| Sticky pages | A vertical pan of a page with sticky boxes stays a copy. `html_fx_sticky_pan_damage` walks the box tree and computes each sticky box's shift at the old and the new offset (the formula of `html_fx_sticky_shift`). A box whose shift changes is repainted where the copy left it and where it is now. A box stuck at the same place on the screen (Wikipedia's pinned column) has its columns left out of the copy and repainted whole: its own pixels compare equal, so neither side moves or sends them. Horizontal pans and more than 16 rectangles still repaint the view. | patch `0061-fx-nsresponsive-scroll.patch` (`redraw_fx.c/h`, `gui.c`) |
| Smooth scrolling | Eased by time: 120 ms per step, quadratic ease-out, a frame at most every 33 ms, the first one at once. A step is four frames (47, 80, 97, 100 %); a late frame jumps to where the easing is, so a busy machine shows fewer frames. | `smooth.h`, patch 0061 (`gui.c` `smooth_tick`, `widget_scroll_y`) |
| Present | The pan copy is a move, not damage: libnsfb's update of the copy destination is ignored (`in_copy`), pending damage inside the source moves with the pixels, the damage the move overwrote is dropped. Refused or overflowing scrolls damage every unsent rectangle (the queued ones too: before, the queued scrolls after a refused one were replayed on the map later, over pixels a DAMAGE had already copied). | `surface.c/h`, `nsfb_surface.c` |
| Width cache | 4,096 slots with 8 probes and a 192 KiB string arena (288 KiB static, was 34 KiB); emptied when three quarters full or out of arena. `CIUKI_NETSURF_WIDTH_CACHE=128` (host only) restores the old capacity as the negative control. | `font.c` |
| Glyph cache | `CIUKI_FONT_CACHE_GLYPHS` 128 -> 512 (byte cap unchanged at 256 KiB), 256 hash buckets. `struct ciuki_font_face` on i686: 24,024 -> 48,600 bytes. | `sdk/sysroot-overlay/include/ciuki/font.h`, `sdk/libfont/font.c`, `tests/host/abi_layout_test.c`, `docs/developer-api.md` |
| T23 record | `[netsurf] present window_ms= presents= scrolls= scroll_px= damage_messages= damage_px= compared_px= copied_px= refused= pans= sticky_pans= sticky_px= full_repaints= view=WxH`, at most every 5 s while the browser presents, 120 records a run. | `nsfb_surface.c`, patch 0061 (`ciuki_pan_stats`) |
| Frame bench | The pan copy reaches the mirrored surface as on CiukiOS (`fb_pan_copy` brackets it). The desktop side charges a `DESK_SCROLL` as the proof (both buffers read), the RAM move and the engine copy (10 ns/px, `deskaccel_test.c`). New fields: `scrolls scroll_px copy_px client_bytes desktop_bytes`; a `verify` frame (a full repaint after the scrolls must publish nothing); a second layout pass at the end. `CIUKI_FRAME_BENCH_COPY=0` models the copy as damage. | `framebench.c`, patch 0061 |

### 6.5 Host measurements (T23 cost model, CPU clock x32; 2026-11-19)

Per 100 px scroll frame (medians of 12), frame bench, the ignored Wikipedia
capture (`build/codex/wiki`: the main page and its two style sheets fetched
2026-11-19; markup and inline scripts kept, images and remote scripts
replaced as `test_nswiki.py` does). "Before" is the same binary with every
negative control set (`CIUKI_NETSURF_STICKY_REPAINT=1
CIUKI_FRAME_BENCH_COPY=0 CIUKI_NETSURF_WIDTH_CACHE=128`); the glyph cache
cannot be switched at run time, so "before" already has the 512-entry glyph
cache (at the integration head `aa15718ea` the 800x526 plot was 30-70 ms).
Plot times are host CPU times x32 and vary by about a third between runs.

| View | Code | Browser ms (plot + present) | Desktop ms | Repainted px | Moved by DESK_SCROLL | Client bytes | Desktop bytes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 800x526 | before | 47.4 (19.8-73.0 plot) | 17.2 | 420,800 | 0 | 2.3 MB | 3.3 MB |
| 800x526 | after | 17.9 (6.8-18.6 plot) | 12.7 | 86,816 | 333,984 | 1.8 MB | 4.6 MB |
| 1016x624 | before | 55.5 (30.2-85.0 plot) | 25.8 | 633,984 | 0 | 3.4 MB | 4.9 MB |
| 1016x624 | after | 22.0 (6.6-23.6 plot) | 19.1 | 109,984 | 524,000 | 2.7 MB | 7.0 MB |

Desktop bytes go up while its time goes down: the proof reads two buffers
and the RAM move writes one, at memory speed; the composition and upload
they replace cost 42 ns per pixel on the T23 model. Per wheel step (100 px):
before about 13 frames, about 1.0 s of CPU (0.33 s on the desktop) at
1016x624; after four frames with smaller strips, about 0.15 s (0.07 s on the
desktop). Glyph cache: a repaint of the capture rasterised 328 glyphs before,
0 after (repaint 76 -> 45 ms). Width cache: the second layout pass of the
capture measured 1,152 strings before and 83 after (994 -> 50 at 800 px).

Wiki-shaped generated page (`test_responsive.py` `wiki_page`, a stuck
pinned column): median browser 12.9 ms, desktop 9.9 ms, repainted 179,918 px
(strip, scroll bar and the column, whose own pixels compare equal), 258,582 px
moved by DESK_SCROLL; the sticky full repaint (negative control) repaints the
whole view every frame.

### 6.6 Remaining

- The desktop's cost of a hinted scroll is proportional to the view (proof,
  RAM move, synchronous engine copy: about 29 ns per moved pixel on the T23
  model, 9.7 ms for 800x526, 15 ms for 1016x624). One step a second or two
  stays under 15 % of the T23 (four frames, 50-70 ms); a wheel turned
  without pause keeps the easing at 30 frames a second, 30-55 % of the CPU
  on the desktop by this model. A proof that does not read every moved row
  needs a protocol change (decision for the lead and fx-deskaccel).
- About 0.5 s in 2 s of the About drag on the T23 was the polled retrace
  wait of the Savage (fx-deskaccel's lane).

### 6.7 T23 records to read

- `[netsurf] present ...` while scrolling Wikipedia: `scrolls=` close to
  `presents=`, `scroll_px` several times `damage_px`, `full_repaints=0`,
  `sticky_pans=` counting the pans with sticky boxes.
- `[netsurf] layout work ... font_measures=` of the passes after the first:
  tens, not about 1,000 with `width_hits` near 937.
- `[cpu] top=` samples taken while the wheel turns: the desktop and NetSurf.
- `[desktop] stall stage=render ... no_frame_ms=` while scrolling: none.
