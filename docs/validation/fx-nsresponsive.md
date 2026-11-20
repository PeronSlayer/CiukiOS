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

## 7. Round 3: page loads (T23 da2b6d17, 2026-11-19 20:59; host record 2026-11-19 23:03)

Owner on the trial machine (Pentium III, S3 Savage, upd12e): NetSurf lags while loading
Wikipedia and its own start page; the cursor and everything lag during loads. Log
`legacy/local/physical/da2b6d17/netsurf-2059.log` (private, read in place).

### 7.1 What the log shows

- L373 `[netsurf] turns count=865 long=83 max_us=1265000 phase=schedule pump_max_us=575000
  schedule_max_us=1264000 input_max_us=231000 redraw_max_us=186000 present_max_us=154000`:
  one scheduler callback held the browser 1.26 s; one fetch pump 575 ms.
- L196 `fetch url=https://en.wikipedia.org/w/load.php stage=done ... bytes=791149`: a 791 KB
  MediaWiki module batch (JavaScript) arrived just before the passes at L308-L321.
- The record could not say what ran: the 12 `turn long` records were spent by the start page.
  Start page (L14-L55): 242 ms (input), 177, 168 and 115 ms (schedule), 164 ms (present).
- L275 `[cpu] top=netsurf#134:731k...,desktop#47:100k...`: the browser took 73 % of the
  2 s window during the load, the desktop 10 %.
- L200 `[cpu] task=netsurf#134 class=2 base=8 effective=9 ... inherited=9` and L293
  `[sched] inherit from=desktop#47 to=netsurf#134 level=9 reason=channel count=1897`: the
  browser's background step (8, round 1) is lifted back to 9 by the desktop's channel
  dependency (`proc/channel.c channel_poll_depend`): the compositor lends its level to the
  client it polls. See 7.6.
- L274 `boosts_input=0/0 ... raw_input=0`: no input in that sample window; L365
  `[desktop] accel ... pointer=hw ... ptrack=armed ptrack_errors=1`.

### 7.2 Causes found on the host (real front end, T23 model = UI-thread CPU x32)

An `LD_PRELOAD` SIGPROF stack sampler (scratch, not committed) on the saved Wikipedia page:
HTML parse 27 %, style selection 19 %, DOM mutation events 15 % (of which `js_event_cleanup`
9 %: an EVENT_MAP lookup and delete for every DOMNodeInserted/DOMAttrModified/
DOMSubtreeModified of the parser), `js_newthread` 5 % (compiling the 140 KB `web.js`
polyfill for every page). On the start page `js_newthread` was 20 % of the process and the
whole 197-306 ms first turn.

1. **Every page compiles the 140 KB web API polyfill** (`web.js`) on the UI thread when its
   script thread is created: 277-306 ms on the T23 model, the start page's first turn.
2. **A large external script is compiled in one UI turn**: the generated 790 KB module batch
   (shaped like MediaWiki's `mw.loader.implement` batches) takes 1,250-1,310 ms on the model,
   the T23's 1,264 ms turn.
3. **libdom ends every DOM event with a JS map delete** even when no script holds an event.
4. **The fetch pump serves every connection in one turn**: up to eight 16 KiB slices plus the
   content handlers' parse of each.

### 7.3 Sources

- Firefox off-main-thread script compilation (ScriptLoader, `JS::CompileToStencilOffThread`;
  small scripts stay on the main thread): https://spidermonkey.dev/blog/2022/01/14/newsletter-firefox-96-97.html,
  https://bugzilla.mozilla.org/show_bug.cgi?id=1809861.
- V8/Chrome code caching (compiled code kept per script and read back):
  https://v8.dev/blog/code-caching-for-devs, https://v8.dev/blog/code-caching,
  background compilation https://v8.dev/blog/background-compilation.
- QuickJS-ng bytecode serialisation `JS_WriteObject`/`JS_ReadObject`
  (`third_party/quickjs-ng/quickjs.h`: `JS_READ_OBJ_BYTECODE` only from a trusted writer;
  format tied to the QuickJS version), https://www.mintlify.com/quickjs-ng/quickjs/api/evaluation/bytecode.
- NetSurf 3.11: `content/handlers/javascript/content.c` (a script content is DONE when its
  handler says so), `content/handlers/html/script.c` (sync scripts unpause the parser on DONE,
  async/defer scripts run on DONE), `content/handlers/html/dom_event.c`
  `dom_default_action_finished_cb` → `js_event_cleanup`, `content/fetch.c` (fetchers polled
  from the scheduler, one slice at a time). https://github.com/netsurf-browser/netsurf

### 7.4 Changes (patch 0063, port files)

| Change | Files |
| --- | --- |
| Work kinds per turn: `js`, `html`, `css`, `box`, `layout`, `image`, `tls`, exclusive time on a stack (QuickJS entries restore a depth: the shim unwinds with longjmp); the `turn long` records carry the split; at exit `[netsurf] work busy_us= <kinds> pump_deferrals=`, `[netsurf] jscache ...` and the four longest turns `[netsurf] turn top rank=N us= <phases> <kinds>` (serial console only; NETSURF.LOG keeps its two lines). Host clock: the UI thread's CPU time. | `responsive.c/h`, `budget.c`, `duk_qjs.c`, `net.c`, `chrome.c`; 0063 (`html.c`, `css.c`, `image_cache.c`) |
| Bytecode cache: every compiled script text of at least 4 KiB is kept as QuickJS bytecode (key: length, FNV-1a 64 of the text, name, strict) in an 8 MiB process cache, least recently used out; a later compile of the same text reads it back. Full bytecode keeps the source text (Function.prototype.toString). | `js_bytecode.h`, `js_bytecode.inc` (in `duk_qjs.c`) |
| Background compile: a fetched script of at least 32 KiB is compiled on one worker thread with its own QuickJS runtime (48 MiB limit, THREAD_PRIORITY_BELOW_NORMAL) and reported DONE only when its bytecode is in the cache (polled every 10 ms); the parser and async queue wait for DONE as for the fetch, so order and semantics are unchanged. A failed compile is still DONE and the UI thread reports the error as before. `web.js` is prewarmed at start-up (`js_initialise`); a UI compile of a text the worker is compiling waits for it (a join) instead of compiling it twice. | 0063 (`javascript/content.c`, `dukky.c`) |
| `js_event_cleanup` returns at once while no EVENT_MAP entry exists in the process (only `dukky_push_event` adds them). | 0063 (`dukky.c`) |
| Fetch pump budget: after 12 ms (T23 model) of the pump phase, the remaining connections wait for the next turn, which starts with them (round robin). | `net.c` |

Host negative controls (same binary): `CIUKI_NETSURF_JS_CACHE=0` (no cache, no background
compile), `CIUKI_NETSURF_JS_BACKGROUND=0` (cache only).

### 7.5 Host twin (T23 model: UI-thread CPU x32; 1018x685 as on the T23)

| Page | Code | Longest turn (max input lag / frame) ms | Its JS ms | UI work, sum of kinds, ms | JS total ms |
| --- | --- | --- | --- | --- | --- |
| Start page (about:welcome) | before | 284 | 277 | 422 | 360 |
| Start page (about:welcome) | after | 80 | 72 | 225 | 154 |
| Saved Wikipedia main page (no scripts) | before | 359 | 291 | 2,074 | 375 |
| Saved Wikipedia main page (no scripts) | after | 253 (first paint: layout 71 + redraw 150) | 0 | 1,822 | 157 |
| Same + 790 KB async module batch | before | 1,310 | 1,280 | 3,401 | 1,661 |
| Same + 790 KB async module batch | after | 261 | 238 | 2,049 | 392 |

The browser handles no input during a turn, so the longest turn is both its maximum
input lag and its longest interval between frames. The desktop pointer does not depend on
it (rounds 1-2). "UI work" is the sum of the seven kinds. The host's `busy_us` also counts
idle turns of the host harness, whose wait does not block, while a background job is
pending; the target waits with `poll(timeout)`. The worker's compile is on another thread:
809 KB in 73 ms host (about 2.3 s of T23 CPU, at below-normal priority). The start page's
"after" includes a join on the host (the prewarm had not finished): there the UI thread
waits for the worker's remaining compile. On the T23 the 3.3 s start-up (L16) should leave
the prewarm finished; `jscache joins=0` on the trial will show it.

Bytecode read (release build, `JS_ReadObject`): 809 KB batch 4.8 ms host (about 154 ms on the
model) against 65 ms to compile; `web.js` 0.5 ms against 7.2 ms. Profile after: no
`js_event_cleanup`, DOM event dispatch 15.3 % → 3.2 %.

### 7.6 Remaining (not in this lane)

- **Channel inheritance defeats the browser's background step** (L200, L293). The desktop's
  blocking poll lends level 9 to a client it is not in an RPC with. Kernel/desktop decision.
- Layout passes stay one slice (round 1, decision 6): the longest remaining turns on the host
  are a 221 ms layout and the 150 ms first full paint.
- The JS read and top-level run of a large batch is still one turn (about 250 ms on the
  model). Stripping the source text would save about 44 ms on the model but changes
  Function.prototype.toString.
- No host fixture replays HTTPS, so the pump budget is covered by the 33 network tests
  (no regression) and by `pump_deferrals=` on the T23, not by a new host bound.

### 7.7 T23 records to read

- `[netsurf] turn top rank=1..4 us= ... js_us= html_us= css_us= box_us= layout_us= image_us= tls_us=`
  at browser exit: what the longest turns ran.
- `[netsurf] jscache ... jobs_ok= joins= job_max_ms= job_bytes_max=`: after a Wikipedia load
  expect `jobs_ok>=2` (`web.js` and the 791 KB batch), `jobs_failed=0`, `job_bytes_max` near
  791149, and `hits>=2`. `joins=0` means the prewarm finished before the start page.
- `[netsurf] turns ... max_us=`: compare with 1265000 (da2b6d17); the start page's
  first `turn long` compare with 168000-242000.
- `[netsurf] work busy_us= ... tls_us= pump_deferrals=`: TLS share of the load; deferrals >0
  when several connections deliver at once; `pump_max_us` compare with 575000.

## 8. Round 4 (browser area round 2): no browser turn over 12 ms; REPLY-only priority lending (host record 2026-11-20)

Lead decisions of 2026-11-19 for this round: (1) the kernel lends the desktop's priority to a
client only while the desktop waits for that client's reply, not for frames, keeping the
priority-inversion guarantee for real requests; (2) compiled scripts keep their source text;
(3) round 3's thresholds stand. Goal: split the layout passes (up to 221 ms on the model), the
first full paint (150 ms) and the read/run of a large compiled batch (about 250 ms) so that no
browser turn exceeds 12 ms; an HTTPS host test for the pump budget. Nothing committed; no QEMU,
no image build.

### 8.1 Sources

- NetSurf 3.11 (the pinned source tree): `content/handlers/html/box_construct.c`
  `convert_xml_to_box` (box construction already split into scheduler callbacks);
  `content/handlers/html/html.c` `html_reformat` (the next reflow during a load is due after
  `max(3 x the last reflow, min_reflow_period)`), `content/handlers/html/object.c` (reflow
  while objects arrive only with `incremental_reflow`), `desktop/options.h`
  (`incremental_reflow` true, `min_reflow_period`). The layout pass (`layout_document`) and a
  redraw (`browser_window_redraw`) are single synchronous calls upstream; that is the "bounded
  incremental reflow" this round keeps, adding bounded steps inside the pass.
  https://github.com/netsurf-browser/netsurf
- Gecko interruptible reflow (`nsPresContext::CheckForInterrupt`, `HasPendingInterrupt`):
  https://searchfox.org/mozilla-central/source/layout/base/nsPresContext.cpp. W3C Long Tasks
  (a task over 50 ms delays input): https://w3c.github.io/longtasks/; yielding inside long
  work: https://web.dev/articles/optimize-long-tasks.
- QuickJS-ng 0.18.0 (`third_party/quickjs-ng/quickjs.c`): the interrupt counter
  (`JS_INTERRUPT_COUNTER_INIT`) is decremented on calls and backward jumps only; small blocks
  come from the runtime's arenas (`js_arena_malloc`), not the embedder's allocator;
  `JS_ReadObjectAtoms` accepts the checksum `UINT32_MAX` as "no checksum".
- Windows 98 Resource Kit, chapter 25 (`wrkc25_5.htm`): each Win32 application has its own
  message queue "and, consequently, is not affected by how other tasks access message
  queues": posting input to a busy program does not couple the poster's scheduling to it.
- CiukiOS: `src/kernel/proc/surface.c` `surface_create` allocates and zeroes every page of a
  desktop surface at creation; `src/kernel/proc/channel.c` (ordinary send/read credits,
  `CIUKI_CHANNEL_REPLY`).

### 8.2 Changes

| Change | Files |
| --- | --- |
| `CIUKI_CHANNEL_NOTIFY` (32, the next free channel send flag): a one-way message earns no request credit, so the sender's later poll lends its priority only for requests. The desktop marks every send as a notification except the four that await the program's answer (`DESK_QUERY_END_SESSION`, `DESK_END_SESSION`, `DESK_POWER_EVENT`, `DESK_CLOSE_REQUEST`); input, configure, frame acknowledgements, the hang probe `DESK_PING` and every answer go as notifications. `NOTIFY|REPLY` and framed services/readiness channels refuse it. | `src/kernel/include/ciuki/abi.h`, `src/kernel/proc/channel.c`, `apps/desktop/client.c`, `clipboard.c`, `input.c`; tests `channel_donation_test.c` (`--notify`, negative control: the same unmarked sends lend level 9), `desktop/fake.c`, `desktop_test.c`, `resize_transport.c`, `abi_layout_test.c` |
| Slice points: once a turn holds `CIUKI_TURN_SLICE_NS` (6 ms) of budget time, the next slice point reads the desktop channel into the hold ring (as the keepalive pump did) and ends the turn; the same phase and work kind continue in the next turn. Nothing else runs between two slices, so no structure is seen half-changed; held input is handled after the operation (`span_max_us`). Slice points: layout clock checks (stride 8), the layout tree walks, HTML in 2 KiB pieces, CSS in 512-byte pieces, DOM mutation events, libdom collection walks, box normalisation, the QuickJS interrupt handler (counter 2500), allocator and progress hook, effects rows, TLS records, profile saves, paint bands. | `responsive.c/h`, `budget.c/h`, `duk_qjs.c`, `js_bytecode.inc`, `net.c`, `effects.c`, `profile.c`, `nsfb_surface.c`, `chrome.c`; patch 0064 |
| Progressive paint: `fb_redraw` paints the damaged area in 64-row bands from the top; between bands, when the turn is due, the finished bands are presented and the turn ends. Each band is a clipped redraw of the same document (the frame is identical with slices off). | 0064 (`frontends/framebuffer/gui.c`) |
| QuickJS-ng local change: `js_ciuki_progress` every 256 steps of the GC passes, the bytecode reader, the script and JSON tokenisers and arena allocations (straight-line top-level code made no interrupt check for 7-8 ms of the model). Called on the UI thread only (the hook checks the thread; installed once before the background compiler starts). | `third_party/quickjs-ng/quickjs.c`, `README.ciuki`, `duk_qjs.c` |
| Bytecode cache: a hit compares the whole source text (the 64-bit hash only finds candidates), entries keep the text; the reader's whole-buffer checksum is skipped for this process's own entries (`UINT32_MAX`); the key hash runs 8 bytes a step. | `js_bytecode.inc` |
| libfont `ciuki_font_progress` (public, `<ciuki/font.h>`): after every glyph loaded into a cache and every 64 glyphs of a run. A cold measurement of a paragraph's max-content width was one 5-8 ms step. NetSurf installs its slice point before the font prefetch thread starts. | `sdk/libfont/font.c`, `sdk/sysroot-overlay/include/ciuki/font.h`, `chrome.c`; `tests/host/font/test_font.py` |
| Text measurement misses force the next layout clock read (`ciuki_layout_check_next`). | `budget.c/h`, `font.c` (NetSurf port) |
| Host twin: the RAM window surface is touched at creation, as CiukiOS zeroes desktop surfaces (the first paint otherwise paid 2.8 MB of host page faults x32). Only the host libnsfb (`replay_base.h` included). | 0064 (`libnsfb/src/surface/ram.c`) |
| Records: `[netsurf] turns ... slices= over= span_max_us= band_presents=`, `[netsurf] work ... pump_phase_max_us=`; `CIUKI_NETSURF_TURN_TRACE_US=N` traces every turn over N us (host). Negative controls in the same binary: `CIUKI_NETSURF_TURN_SLICES=0`, `CIUKI_NETSURF_PUMP_BUDGET=0`. | `responsive.c`, `chrome.c`, `net.c` |
| HTTPS pump budget host test: eight gzip style sheets over TLS on two connections. | `tests/host/netsurf/test_network.py` |

### 8.3 Host twin (T23 model: UI-thread CPU x32; 1018x685; `test_responsive` run of 2026-11-20)

"Before" is the same binary with `CIUKI_NETSURF_TURN_SLICES=0` (round 3's turns).
"Span" is the longest operation the held input waits for.

| Page | Longest turn ms, before → after | Turns over 12 ms, before → after | Slices | Span ms |
| --- | --- | --- | --- | --- |
| Start page (about:welcome) | 51.3 → 12.6 | 4 → 1 (12.6, layout) | 24 | 72 |
| Saved Wikipedia main page | 158.8 → 12.0 | 16 → 0 | 174 | 231 |
| Same + 790 KB module batch | 177.2 → 11.7 | 16 → 0 | 198 | 233 |
| Wikipedia-shaped page + 790 KB batch | 204.4 → 15.9 | 8 → 1 (page complete) | 113 | 332 |
| Heavy synthetic page (800x484) | 569.4 → 16.1 | 14 → 2 | 278 | 952 |

Against round 3's code without the script cache (`LoadTurnTests`): module batch 762.6 → 16.1 ms,
start page 256.7 → 16.3 ms. The painted frame is identical with and without slices on all four
pages. Turns over 12 ms left are single steps between two slice points: the history save when a
page completes (profile lock with `fsync`, change marker, History.html rewrite), a bold or
italic face opened during a layout (one 410 KB `read` plus FreeType set-up, kept as one request
by fx-11), and the first step of a scheduler callback. The host clock magnifies host noise x32;
the same page varies by about ±2 ms of the model run to run.

HTTPS pump fixture (ASan/UBSan build, so every cost is about three times the release twin):
budget on `pump_deferrals=1 pump_phase_max_us=59116`, off `pump_deferrals=0
pump_phase_max_us=61334`.

### 8.4 Remaining

- The browser still handles input only after a whole layout pass or script run (span 0.2-0.3 s
  on Wikipedia, 0.95 s on the heavy page): the desktop channel is read and paint bands are
  presented every slice, but the pass itself is not resumable (as upstream NetSurf). A
  resumable layout in the manner of Gecko's interruptible reflow would be its own work item.
- The host twin has no desktop channel: band presents (`band_presents`) are exercised only on
  CiukiOS; the host proves the bands' pixels and the turn bounds.
- History save on page completion: one 7-8 ms file-system step on the twin; on the T23 the
  `fsync` is real disk time on the UI thread. Moving it to a worker thread is a proposal.
- The target NetSurf needs the SDK rebuilt with this libfont (`ciuki_font_progress`); the
  canonical build rebuilds the SDK from the tree.

### 8.5 T23 records to read

- `[netsurf] turns count= long= max_us= phase= ... slices= over= span_max_us= band_presents=`
  (NETSURF.LOG and serial): `max_us` against 1265000 (da2b6d17); `over` near zero;
  `band_presents>0` after a first paint; `span_max_us` is the browser's own input latency.
- `[netsurf] work busy_us= js_us= html_us= css_us= box_us= layout_us= image_us= tls_us=
  pump_deferrals= pump_phase_max_us=` (serial): `pump_phase_max_us` against 575000.
- `[netsurf] turn top rank=1..4 us= ...` and `[netsurf] jscache ... joins= job_max_ms=`.
- `[cpu] task=netsurf#NN class=2 base=8 effective=8 ... inherited=0` during a load, and
  `[sched] inherit from=desktop#NN to=netsurf#NN level=9 reason=channel count=` far below
  da2b6d17's 1,897 (only shutdown, power and close requests lend).

## 9. Browser area round 3: input handled during the operation; history saved off the UI thread (host record 2026-11-20)

Lead decisions of 2026-11-20 for this round:

1. PING and answers give no priority, as in Windows 98 (accepted).
2. Input must be handled within one turn even during a Wikipedia layout (0.23-0.33 s of the T23
   model before this round). The layout must stay byte-identical.
3. History saving (profile lock, sync, History.html rewrite) moves to a background thread.
4. The SDK rebuild is the canonical build's job.
5. fx-11's single-read rule stays.

Nothing is committed, and nothing in this round ran on QEMU or the hardware.

### 9.1 Sources

- **NetSurf 3.11 (this tree, `build/external/netsurf-all-3.11`) as upstream design.**
  - `content/content.c content__reformat` sets `c->locked` around `handler->reformat`.
    `content_redraw`, `content_scaled_redraw` and `content_exec` refuse a locked content ("not
    safe to attempt redraw", "Not safe to do stuff").
  - `desktop/browser_window.c browser_window_redraw_ready` reports a locked current content as
    not ready ("Can't render locked contents").
  - `content/handlers/html/private.h` documents `reflowing` as "Whether a layout (reflow) is in
    progress". `interaction.c html_overflow_scroll_callback` and `box_textarea.c` drop redraw
    requests while it is set ("Can't redraw during layout, and it will be redrawn after layout
    anyway").
  - NetSurf therefore already expects code to run while a layout is in progress, and it guards
    the content for that case. The layout pass itself (`html_reformat` → `layout_document`) is
    one synchronous call, called synchronously by eight callers (`content__reformat`, object
    and web-font callbacks, `browser_window_content_ready`, printing). Its result is read right
    after it returns, for example by `content_set_done` and the history thumbnail.
  - I could not fetch the old NetSurf 2.x sources (`gui_multitask`) to cite them. The 404s are
    recorded in the report.
- **Mozilla, Gecko:Reflow Refactoring (interruptible reflow),
  https://wiki.mozilla.org/Gecko:Reflow_Refactoring.** Gecko interrupts a reflow and leaves the
  rest dirty for a later pass. NetSurf has no incremental layout to resume from, so I did not
  copy that model.
- **Windows 98 Resource Kit (`build/rskt`, read-only), ch. 25 (separate message queues).**
  Posted messages and the hung-application probe give no priority boost; this backs lead
  decision 1.

### 9.2 Decision and design

The pass is not cut into separately scheduled pieces. Cutting it would make `content__reformat`
asynchronous for its eight synchronous callers, and each of them reads the result immediately.
Instead, each slice point that is due runs a restricted UI turn, called a **yield turn** (full
contract in `sdk/netsurf/port/responsive.h`).

**When a yield turn runs.** A slice point runs one when either of these reaches
`CIUKI_TURN_SLICE_NS` (6 ms):
- the running turn;
- the time since the last turn that handled input.

**What a yield turn does.**
- The surface reads the channel and answers PING.
- It gives the chrome the held input packets, oldest first, while the chrome can take them
  without touching the content (`ciuki_chrome_yield_safe`, mirroring `ciuki_chrome_input`):
  - pointer motion and hover;
  - a left press on a toolbar button (the command runs on the release);
  - a press in the address box, and the end of an address selection drag;
  - editing keys and text in the address box.
- Page input is only queued as frontend events. `gui.c` dispatches it after the operation.
- The first packet that could run a command stops the hand-over. That packet, and everything
  behind it, waits in order for the main loop: button releases, shortcuts, Enter, Esc, Tab,
  menus, popups, dialogs, the tab strip, resizes and activation.
- It repaints the chrome strips (`ciuki_chrome_yield_render`) and presents the frame.

**What a yield turn never touches:** the box tree, the DOM, the script heap and the fetchers.
That is why the operation resumes where it stopped and the frames are identical. Its time is
also kept out of every layout span's elapsed time and deadline (`budget.c`), so the 75 ms and
10 s layout limits accept and reject exactly as before.

**Yield points.**
- the layout clock checks (`budget.c`);
- the layout tree walks (patch **0066**, `LAYOUT_SLICE_POINT`);
- the boundaries between paint bands;
- every other `ciuki_turn_slice_*` point in the pump, schedule and input phases: HTML and CSS
  pieces, DOM events, libdom walks, box normalisation, QuickJS (interrupt handler, allocator
  and progress hook), and TLS records.

**Quiet points** (they only end the turn):
- libfont's progress hook (the chrome draws its text with libfont);
- plotting (effects, the text keepalive) and printing;
- the profile's file work;
- every point in the redraw and present phases except the band boundaries.

**Re-entrancy.** A yield turn reached while chrome code is on the stack does nothing. That
covers the chrome's render, its toolkit event callback and its scheduled ticks
(`ciuki_chrome_reentered`). The surface also refuses a yield turn inside its own input
dispatch (`in_input`).

**History save.** `ciuki_profile_history_save_async` (`profile.c`) starts a job on a
128 KiB-stack thread. The job owns copies of:
- the pending visits, with their serials;
- the clear marker and the retention days;
- the change token this window last saw.

The thread takes the profile lock, imports History.html into its own list, adds the copied
visits (none if another window cleared the history in the meantime), writes the file, and
reports back. `profile_poll` adopts the result on a later UI turn: the new list plus the
visits made since the job started.

Rules around the job:
- A request made while a save is running is folded into one more save.
- Reload, forget, profile transactions and the synchronous save at exit first wait for the
  running job.
- If nothing else changed the profile meanwhile, the job's own change token counts as seen, so
  the window no longer reloads everything one second after its own save.
- If no thread can be created, the save runs synchronously, as before.

While fixing a regression this round exposed, I also changed `responsive.c`: work kinds are now
charged only inside a turn. Start-up work was charged to a kind but to no turn, and the removed
UI-thread history save had been hiding the difference in `LoadTurnTests`.

### 9.3 Host figures

All figures use the T23 model: UI-thread CPU time ×32, 1018×685, `CIUKI_NETSURF_YIELD_PROBE=1`
(the stand-in yield turn of the host twin). The negative control is `CIUKI_NETSURF_TURN_YIELD=0`.

**Logs:**
- `build/codex/areabrowser3-resp-YieldTests.log` (Yield runs);
- `build/codex/areabrowser3-resp-SliceTests.log` and `areabrowser3-resp-TurnTests.log` (the
  max-turn figures in the last paragraph).

**Column meanings:**
- **Layout gap:** the longest layout work without a turn that handled input.
- **Whole-load gap:** the longest work of any kind without a turn that handled input.

| Page | Layout pass ms | Layout gap ms, off → on | Whole-load gap ms, on | Yield turns | Longest yield turn ms | Frame |
| --- | --- | --- | --- | --- | --- | --- |
| Wikipedia-shaped | 275 | 270 → **11.9** | 14.4 | 78 | 0.024 | identical |
| Saved Wikipedia main page | 208 | 208 → **11.2** | 14.0 | 132 | 0.019 | see below |
| Heavy synthetic page | 813 | 796 → **12.8** | 12.8 | 259 | 0.028 | identical |

**Saved Wikipedia frame.** Identical with and without yield turns in three of six runs this
round. Section 8 notes that this capture is not deterministic run to run even without slices
(a throttled reflow sometimes lands after the capture); the two deterministic pages are
identical in every run.

**Whole-load gap, before vs after extending yields.**
- Before yields were extended beyond the layout (logs overwritten): 91-222 ms.
- After: at most 14.4 ms (the table above), and 18.3 ms on one run of the Wikipedia-shaped page.
- The same page measured 9.8 and 11.3 ms on two reruns, with a load average of 4-6 on the
  workstation.

**Not changed by this round:** `span_max_us` (work between two main-loop input reads, when held
page input is dispatched) stays at 0.2-0.3 s on Wikipedia.

**Longest turns** on the slice suites: 11.6-12.7 ms, with 15.2 ms once on Wikipedia plus the
790 KB batch. All are traced and within the 18 ms bound.

**History save.**

| Case | Result |
| --- | --- |
| Another window holds the profile lock for 300 ms; `ciuki_profile_history_save_async` | Returns in 0 ms; the save lands after about 315 ms |
| Same case, synchronous save (the code before this round) | Blocks the calling thread about 316 ms |

The history save is clean under ThreadSanitizer (`profile_test.c`).

### 9.4 Remaining

- Page input (a click, the wheel or keys on the page) is queued during an operation and
  dispatched when the operation ends (`span_max_us`). Chrome input, hover, PING and presents are
  handled within one turn. Scrolling the page during a layout would need a frame that does not
  read the locked content (for example a blit of the last frame); that is a decision for the
  lead.
- Commands (button releases, Enter, shortcuts) wait for the end of the operation too. The
  pressed state appears at once.
- The host twin has no desktop channel. The yield turn's surface side is proven by `nsfb_test.c`
  and the chrome rule by `chrome_cursor_test.c`. The real yield turn's cost (chrome repaint and
  present) is measured only on CiukiOS (`[netsurf] yields max_us=`).
- `profile_poll`'s own reload after another window's change still runs on the UI thread.

### 9.5 T23 records to read

- **`[netsurf] yields count= packets= held= max_us= gap_max_us= layout_gap_max_us=`** (serial)
  - `count`: above 0 during loads.
  - `packets`: input handled inside operations.
  - `max_us`: the yield turn's own cost.
  - `gap_max_us`: the longest work without input handling; compare it with `span_max_us`.
- **`[netsurf] history saves= ok= failed= folded= waits= own_tokens= sync= max_us=`** (serial)
  - `failed` and `sync` should be 0.
  - `max_us`: the background save's duration on the disk.
- **`[netsurf] turns ...`** as in §8.5.
  - `span_max_us` is now the latency of page input only.
  - The desktop's "not responding" should no longer appear during a layout, because PING is
    answered in yield turns.

## 10. Browser area round 4: the page keeps answering during an operation; profile reload off the UI thread (host record 2026-11-20)

Lead decisions of 2026-11-20 for this round (the owner wants no input lag at all):

1. During a layout or script operation the page keeps answering. The wheel and the scroll bar
   scroll the last painted frame at once, and re-layout catches up. Stop, Back, Close and the
   address bar cancel a running layout or operation at its next slice point, like upstream
   NetSurf's content abort. Clicks on links are queued and applied in order.
2. Round 3's wider slicing scope (HTML parsing, QuickJS) is accepted.
3. Round 3's self-reload skip after a window's own background save is accepted.
4. The profile reload after another window's change moves off the UI thread.

Target on the T23 model: at most one frame between input and screen during a Wikipedia load.
Nothing is committed, and nothing in this round ran on QEMU or the hardware.

### 10.1 Sources

- **NetSurf 3.11 (this tree).** `content/handlers/html/html.c html_stop` cancels a loading
  content by a flag: "Still loading; simply flag that we've been aborted;
  html_convert/html_finish_conversion will do the rest". `desktop/browser_window.c
  browser_window_stop` aborts the loading and current contents (`hlcache_handle_abort`).
  `content.c content__reformat` locks the content around `handler->reformat`; the layout pass
  already unwinds through its expiry checks (`ciuki_layout_expired`, f6-20), used here for the
  cut.
- **Firefox Async Pan/Zoom**, https://firefox-source-docs.mozilla.org/gfx/AsyncPanZoom.html:
  "The compositor in theory can continuously composite previously rendered content"; unpainted
  area shown during an async scroll "is referred to as "checkerboarding""; for input that
  content may cancel, APZ waits for the content's answer only up to a deadline ("400ms ... on
  desktop").
- **Chrome, Inside look at modern web browser (part 4)**,
  https://developer.chrome.com/blog/inside-browser-part4: "Compositor thread can create a new
  composite frame completely independent of the main thread"; regions with event handlers are
  the "Non-Fast Scrollable Region"; "you can pass `passive: true` options in your event
  listener".
- **WICG EventListenerOptions explainer**,
  https://github.com/WICG/EventListenerOptions/blob/gh-pages/explainer.md: with passive
  listeners "a user agent is free to start scrolling immediately without waiting for
  JavaScript".
- **MDN `Window.stop()`**, https://developer.mozilla.org/en-US/docs/Web/API/Window/stop: it
  "stops further resource loading in the current browsing context, equivalent to the stop
  button in the browser".
- **CiukiOS**: `apps/desktop/protocol.c desk_event_message` sends every input packet with the
  kernel's input time (`monotonic_ns`), so the browser can measure input-to-screen lag.

### 10.2 Decisions and design

**Scrolling the last frame (yield turn).** In a yield turn (round 3) the surface no longer
queues a wheel step on the page: `ciuki_frontend_yield_wheel` (patch **0067**, `gui.c`) moves
the window by the frontend's step (100 px a detent), copies the view's pixels (on CiukiOS the
copy becomes `DESK_SCROLL`), fills the uncovered strip with white, commits the offset and
repaints the scroll bars. A press on a scroll bar and the drag that follows go to the bar's own
handlers (`fbtk/scroll.c`, `fbtk_scroll_held`) through `ciuki_frontend_yield_pointer`, and the
pan they ask for is applied the same way. Nothing here reads the content except its extents,
two fields a pass writes only when it completes. After the operation the main loop repaints the
queued strips. It repaints the whole view when the page has sticky boxes (the copy moved them).
It also tells the page's scroll listeners. Inside a paint (between bands) the paint stops at its
band and the whole view is queued.

- The wheel scrolls the window, not an inner scrolling box under the pointer, and page wheel
  listeners are treated as passive (no `preventDefault` during an operation). Outside an
  operation the wheel takes the normal path, scrolling boxes and listeners included.
- **Order of queued page events.** A scroll posts a marker (`NSFB_EVENT_CIUKI_SCROLLED`,
  `libnsfb_event.h`) behind the page events already queued. Until the main loop consumes it,
  the click and motion handlers subtract its offset, so a click queued before the scroll hits
  what the user saw when clicking. A queue overflow drops the markers
  (`ciuki_frontend_marker_reset`).

**Cancellation.** After the hand-over, the yield turn scans the held packets.
`ciuki_chrome_yield_cancels` (chrome.c) mirrors `ciuki_chrome_input` and recognises these
commands:

- Esc (Stop);
- Alt+Left and Alt+Right (Back, Forward);
- Ctrl+R (Reload) and Ctrl+W (close the tab);
- Enter in the address box;
- the release of a pressed Back, Forward, Reload, Stop or Home button over it;
- `DESK_CLOSE_REQUEST` (handled by the surface).

Any of them calls `ciuki_turn_cancel_request`. The running operation then ends at its next
slice point:

| Operation | Where it ends | What happens |
| --- | --- | --- |
| Layout pass | `budget.c ciuki_layout_cancel_now`, at the next expiry check or forget-measures step | Cause `CIUKI_LAYOUT_CANCELLED`. Not an error page: the content keeps its last extents and is neither painted nor hit tested (`html_redraw`, `html_mouse_action`). Its next redraw schedules a new pass, unless its window is loading another page (`html.c ciuki_layout_retry`). |
| Script | QuickJS's interrupt handler | Ends as at its time limit. |
| Paint | Its next band | The rest stays queued. |
| Fetch pump | Its next connection | The other connections wait. |

The surface clears the request when the main loop dispatches the held ring. The command then
runs in order with the rest of the input.

- **Clicks queued before the command.** If page clicks wait in the frontend queue before the
  command, the layout is not cut (`kept_layouts`): the clicks must hit a complete layout. The
  clicks and the command follow the pass in order.
- **Existing defect found.** Cutting the saved Wikipedia page inside `layout_position_absolute`
  reached `layout_calculate_descendant_bboxes` on a partial tree
  (`Assertion box->width != UNKNOWN_WIDTH`). `layout_document` had no expiry check between
  positioning and the bounding boxes, so the 75 ms / 10 s time limit could hit the same
  assertion. Patch 0067 adds the check.

**Profile refresh.** `ciuki_profile_refresh_async` (profile.c) starts a check on a 128 KiB-stack
thread:

- It reads the change token and the clear marker.
- If either moved, it takes the lock, imports History.html into its own list and compares
  Bookmarks.html's identity (device, inode, size, time).

`profile_poll` (chrome.c) adopts the result:

- The new history list plus the visits not yet saved.
- The cross-window clear rule.
- A re-read of the bookmarks only when Bookmarks.html was replaced. NetSurf's hotlist (libdom,
  treeview) belongs to the UI thread. The file is replaced by rename, so it needs no lock to be
  read whole.

`ciuki_profile_replace` records the window's own change token (when nothing else changed the
profile since it last looked) and the identity of a Bookmarks.html it wrote, so its own saves
are not reloaded (as decision 3 for history).

### 10.3 Host figures (T23 model: UI-thread CPU ×32, 1018×685; `AsyncTests`, `areabrowser4-resp-AsyncTests.log`)

The host twin has no desktop channel. `CIUKI_NETSURF_INPUT_PROBE` plays input into the real
front end during a layout pass of the loaded page (`responsive.c` host probe), and
`CIUKI_NETSURF_PROBE_FRAMES` keeps the frame after each action. `lag_us` is the input-to-frame
time of an input that arrived right after the previous input-handling turn: the gap since that
turn plus the action's own work.

| Case | Round 4 | Negative control (same binary) |
| --- | --- | --- |
| Wheel during the pass, Wikipedia-shaped page (2 steps) | lag 7.8-8.1 ms (gap 6.1 + scroll of the frame 1.8-2.1) | `CIUKI_NETSURF_TURN_ASYNC=0`: the frame does not move; first step served 71 ms after it arrived (lag 122 ms) |
| Wheel during the pass, saved Wikipedia main page (3 steps) | lag 7.9-8.0 ms; frames moved by exactly 100/200/300 px | - |
| Scroll-bar thumb drag (press, 2 moves, release) | 6.4-8.0 ms each; same final frame as the drag played after the pass | `TURN_ASYNC=0`: all four queued, frame unchanged during the pass |
| Stop during the pass, Wikipedia-shaped page | pass cut 0.14-0.15 ms after the request; Stop ran 0.5 ms after it; final frame identical to the uncancelled page | `CIUKI_NETSURF_TURN_CANCEL=0`: Stop ran 78-83 ms later |
| Stop during the pass, saved Wikipedia main page | cut 0.15-0.86 ms; Stop ran 4.8-5.0 ms after it | `TURN_CANCEL=0`: 34-35 ms |
| Click on link A queued in the pass, then a wheel step | page A opened (one marker) | `CIUKI_NETSURF_ASYNC_LAG=0` (no markers): page C, the link the scroll brought under the click |

**Frames checked by the test and viewed** (PNG copies in `build/codex/areabrowser4-frames/`):

- The pass-time frames are the frame before them moved by 100, 200 and 300 px, with a white
  strip below (`check_shift`).
- After the pass, the page is laid out and painted at 200 px, byte-identical to the same page
  scrolled 200 px with no input during the pass.
- A drag of 40 px of thumb jumps more than a view: the whole view is white until the pass ends
  (checkerboarding), and the scroll bar shows the new position.
- The cancelled saved Wikipedia page's final frame differs from the uncancelled one only in
  the known nondeterministic alt-text boxes of that capture (§8.3).

**Turn bounds.**
- The yield and slice suites still pass. On the final run the saved Wikipedia capture's layout
  gap was 17.0 ms in YieldTests and 13.0 ms in AsyncTests, against the 18 ms bound (round 3:
  11.2-14.0 ms; the host clock is ×32, so host noise is too).
- A wheel step adds 1.8-2.3 ms of the model to its yield turn (`[netsurf] async max_us`).

**Profile** (`profile_test.c`, ASan/UBSan and ThreadSanitizer):

| Case | Result |
| --- | --- |
| Another window changed the profile and holds the lock for 300 ms; `ciuki_profile_refresh_async` | Returns in 0 ms; 292 polls each under 50 ms; adopted after 307 ms |
| Same case, the reload before round 4 (change check, transaction lock, history reload) | Blocks the calling thread for 310 ms |

### 10.4 Remaining

- **The wheel during an operation.**
  - It scrolls the window only. An inner scrolling box under the pointer, page wheel listeners
    (treated as passive) and the horizontal wheel wait for the end of the operation.
  - A drag of more than a view shows white until the pass ends.
- **Commands that do not cancel.** These wait for the end of the operation:
  - context-menu commands (Stop or Back from the right-click menu);
  - a click on an address suggestion;
  - closing a tab by its button or a middle click;
  - Ctrl+L and the other shortcuts.
- **What a cut cannot stop.**
  - Text/plain passes are not cut.
  - A script is interrupted, not suspended: page scripts that run while a request stands (until
    the command is dispatched) are interrupted too.
- **Cut passes and navigation.** After a cut pass the window shows the last frame until the new
  pass. If the window is loading another page the old content is not laid out again, so a
  failed navigation keeps the last frame until the next redraw.
- **What the host twin does not cover.**
  - The lag record measures to the browser's present, not the desktop's composed frame (one
    more frame at most).
  - The real cost of a yield turn with chrome repaint, present and the desktop's `DESK_SCROLL`
    engine copy is only measurable on CiukiOS.
- **The bookmarks re-read.** When another window replaced Bookmarks.html, the re-read
  (`hotlist_init`) still runs on the UI thread, in one step.

### 10.5 T23 records to read (serial console, at browser exit)

- `[netsurf] yields count= packets= held= max_us= gap_max_us= layout_gap_max_us=`: unchanged.
  `max_us` now includes the scrolls of the last frame.
- `[netsurf] async scrolls= px= wheels= bar_events= markers= cut_paints= catch_ups= max_us=`.
  - `scrolls>0` after turning the wheel during a Wikipedia load.
  - `max_us` is the cost of one scroll of the frame (copy, fill, bars; the T23's real memory
    speed).
- `[netsurf] cancels requests= layouts= scripts= paints= pumps= kept_layouts= cut_max_us= max_us=`.
  - Press Stop, Back or Enter in the address box during a load.
  - `cut_max_us` is the time from the request to the cut.
  - `max_us` is the time back to the main loop. Expect both under one frame.
- `[netsurf] lag samples= max_us= over_frame= scroll_samples= scroll_max_us= scroll_over_frame= frame_us=16667`.
  - Measured from the kernel's input time to the browser's present.
  - Target: `scroll_max_us` under 16667 and `scroll_over_frame=0` during a Wikipedia load.
  - `max_us` covers every input, including page input handled after an operation.
- `[netsurf] profile refreshes= unchanged= adopted= bookmarks= failed= ui_max_us= max_us=`.
  - `failed=0`.
  - `ui_max_us` is the UI thread's share: a bookmarks re-read only when another window
    replaced them.
- `[netsurf] layout slow ... cancelled=1` for a pass a command cut.

## 11. Browser area round 5: canvas-coloured strips, every command cancels, cut passes leave no state, bookmarks off the UI thread (host record 2026-11-20)

Lead decisions of 2026-11-20 on round 4:

1. During an operation the wheel scrolls the whole window and page wheel listeners cannot
   block it: accepted (Internet Explorer on Windows 98 behaves alike).
2. Cache the page's background colour at the last paint and fill the uncovered strips with it,
   never white.
3. Extend cancelling to every command: the right-click menu's commands, address suggestions,
   closing a tab, a middle click.
4. Interrupting every page script while a command waits: accepted.
5. The window's own bookmark saves no longer reload: confirmed.

The round also closes these round-4 remaining items:
- Stop and Back cut plain-text passes too.
- After a cut followed by a failed navigation, the old page repaints at once.
- Re-reading the bookmarks that another window replaced runs off the UI thread.
- The horizontal wheel scrolls the last frame too.

Nothing is committed, and nothing in this round ran on QEMU or the hardware.

### 11.1 Sources

- **CSS 2.1 §14.2, The background**, https://www.w3.org/TR/CSS21/colors.html#background.
  - "The background of the root element becomes the background of the canvas and covers the
    entire canvas".
  - For an HTML root element whose background is transparent with no image, "user agents must
    instead use the computed value of the background properties from that element's first HTML
    "BODY" element".
  - NetSurf applies this rule in `content/handlers/html/redraw.c html_redraw_find_bg_box`. The
    cached colour follows the same rule.
- **Firefox Async Pan/Zoom**, https://firefox-source-docs.mozilla.org/gfx/AsyncPanZoom.html#checkerboarding:
  when a scroll reaches an area not yet painted, users "see unpainted content; this is referred
  to as "checkerboarding"". Round 4 filled that area with white. Round 5 fills it with the
  page's canvas colour.
- **WM_MOUSEHWHEEL**, https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-mousehwheel:
  "A positive value indicates that the wheel was rotated to the right". CiukiOS's
  `CIUKI_INPUT_HWHEEL` uses the same sign (fx-usbhid, patch 0034: buttons 6 and 7, 100 px a
  step).
- **WHATWG Encoding Standard, Names and labels**, https://encoding.spec.whatwg.org/#names-and-labels.
  The label "iso-8859-1" names windows-1252. NetSurf writes Bookmarks.html with that label
  (`desktop/hotlist.c hotlist_export`, with `utf8.inc utf8_to_html`), and hubbub reads it as
  windows-1252.
- **HTML Standard, numeric character reference end state**,
  https://html.spec.whatwg.org/multipage/parsing.html#numeric-character-reference-end-state.
  - References 0x80-0x9F are replaced through the windows-1252 table (0x80 → U+20AC).
  - 0x00, values above 0x10FFFF and surrogates become U+FFFD.
  - The off-thread parser hands every such case back to the UI thread's reader (below).
- **NetSurf 3.11 (this tree).**
  - `desktop/hotlist.c hotlist_load` / `hotlist_load_directory_cb`: the first `<ul>` of the
    body; `<li>` → `<a>` text and `href`; `<h4>` followed by `<ul>` is a folder (a `<ul>`
    without its `<h4>` is skipped); `id="default"`. libdom and libwapcaplet strings belong to
    the UI thread.
  - `desktop/browser_window.c`: the points where `loading_content` is dropped without replacing
    the current content (Stop, a download, an error that opens a question).
  - `content/handlers/text/textplain.c`: the plain-text pass and its memory admission scan.
  - `content/handlers/html/layout.c`: `layout_forget_measures` resets only non-zero space widths
    (0 means "no space follows"), and `layout_minmax_*` keep `max_width` between passes.
- **Windows 98 Resource Kit** (`build/rskt`, ch. 25): posted messages and the hung-application
  probe give no priority boost. Decisions 1 and 4 keep that model.

### 11.2 Changes

The NetSurf changes are in patch **0068** (`0068-fx-nsresponsive-round5.patch`; 0067 was the
highest on every branch and worktree).

**Canvas colour (decision 2).**
- `redraw_fx.c html_fx_canvas_colour` returns the root's background colour, else the body's,
  else white. Non-HTML contents return white, which is what they paint on.
- `gui.c fb_redraw` caches the colour after every complete paint (not after a cut one). While a
  pass runs or is cut, the content is unreadable and the cache keeps its colour.
- `ciuki_async_fill` fills the uncovered strips with the cached colour.
- `CIUKI_NETSURF_ASYNC_BG=0` restores round 4's white (the host negative control).

**Horizontal wheel.** `gui.c ciuki_frontend_yield_hwheel` takes the window's step (100 px, as
buttons 6 and 7) and moves the last frame like the vertical wheel. `nsfb_surface.c async_take`
gives it `CIUKI_INPUT_HWHEEL` in yield turns.

**Every command cancels (decision 3).** `chrome.c ciuki_chrome_yield_cancels` now returns one of
three answers.

| Answer | Commands |
| --- | --- |
| `CIUKI_CHROME_CANCEL_ALL` (the pass may be cut) | Esc; Alt+Left/Right; every toolbar button released over itself (Back, Forward, Reload, Stop, Home, Bookmark, New tab, New window, Library, Wallpaper, Allow pop-up); Enter in the address box; a release on an address suggestion (`du_combo_item_at`, new in libdeskui); a press on another tab or on a tab's close box; a middle press on a tab; the browser's Ctrl shortcuts (R, W, T, Tab, L, N, O, B, H, J); the right-click menu's items except those below |
| `CIUKI_CHROME_CANCEL_KEEP_LAYOUT` (scripts and paints end, the pass finishes, then the command runs) | Commands that read the layout: the menu's Copy, Select All, Print and its text-field items; Ctrl+P; every other Ctrl or Alt chord (the page's, or editing in the address box); the context-menu key (it hit-tests the page); an access key in an open menu |
| `CIUKI_CHROME_CANCEL_NONE` | Hover, a press that only arms a button, a release away from its button, a disabled item, a separator, keys that move a menu's highlight |

How the surface uses the answers (`nsfb_surface.c cancel_scan`):
- It classifies every held packet in order.
- A scan state carries the pointer, the modifiers and a held left press of the packets before.
  The packets held while a menu is open never reached the chrome.
- The pass is cut only when no command in the sequence reads the layout and no page click waits
  before them (round 4's rule).

Dialogs still run their own commands without cancelling (§11.4).

**Plain-text passes are cut** (`textplain.c`).
- The pass is cancellable. A cut is not an error: the content keeps its last extents, is neither
  painted nor hit tested, and its next redraw asks for a new pass. This mirrors patch 0067's HTML
  path.
- The memory admission scan over the whole text is now a yield point every 16 KiB. Before, it
  held the T23 model for 40 ms on a 4.6 MB file.

**The old page repaints after a failed navigation.**
- A content whose pass was cut sets `content->ciuki_layout_resume`.
- `browser_window.c ciuki_bw_resume_cut` calls it when the navigation that left the content in
  place ends without replacing it: Stop, a download, or an error whose handler opens no new page.
- The new pass is scheduled at once. It still waits while another page is loading.
- `CIUKI_NETSURF_CUT_RESUME=0` is the negative control.

**Defect of round 4 found and fixed: a cut pass left state behind.**
- What went wrong:
  - When a cut interrupted a measurement, `font.c font_width_plain` stored width 0 and returned
    an error.
  - Several layout sites ignore that error and store the width.
  - A box's space width of 0 means "no space follows", and `layout_forget_measures` never resets
    0, so the space was lost for good.
  - The Wikipedia-shaped page then painted "governmentisland" after a Stop at yield 3, in 5 of 6
    runs once the page had settled. Round 4's tests captured before the page settled, so they
    missed it.
- Intrinsic widths that a cut pass computed from interrupted measurements also stayed cached.
- The fix:
  - An interrupted measurement now reports 1 layout unit, which the next pass resets and
    measures again.
  - The first pass after a cut forgets every box's `min_width`/`max_width`
    (`layout.c ciuki_layout_forget_minmax`, called from `html.c`).
- `CIUKI_NETSURF_CUT_RESET=0` is the negative control.

**Bookmarks off the UI thread** (`bookmark_records.h`, `profile.c`, `chrome.c`, `hotlist.c`).
- When the refresh check finds Bookmarks.html replaced, its thread reads the file from one open
  descriptor (the identity comes from `fstat` on that descriptor) and parses it into records:
  `ciuki_bookmarks_parse`.
- The parser accepts exactly NetSurf's own format and yields the tree `hotlist_load` builds.
  Anything else (other elements, references it never writes, bytes 0x80-0x9F, CR, NUL, an empty
  title, a `<ul>` without its `<h4>`, more than 32 levels) is "not handled".
- The UI thread builds the hotlist from the records (`ciuki_hotlist_init_records`). If the file
  was not handled, or the records fail, it reads the file as before (`fallbacks`).
- `CIUKI_NETSURF_BOOKMARKS_THREAD=0` (host only) is the negative control.

### 11.3 Host figures

All figures use the T23 model (UI-thread CPU ×32), 1018×685. Logs:
`build/codex/areabrowser5-resp-Round5Tests.log` and `areabrowser5-resp-AsyncTests.log`.

| Case | Round 5 | Negative control (same binary) |
| --- | --- | --- |
| Wheel, then horizontal wheel, during a pass; dark wide page (canvas `#1b2230`) | wheel lag 7.9 ms, horizontal wheel lag 7.7-7.9 ms (apply 1.7 ms); strips `#1b2230` (`fill=1b2230`); final frame identical to the same two steps taken before the pass | `ASYNC_BG=0`: strips white; `TURN_ASYNC=0`: both steps queued, frame unchanged during the pass |
| Saved Wikipedia main page, 3 wheel steps | strips `#f8f9fa` (its canvas), frames moved by exactly 100/200/300 px | - |
| Stop during a plain-text pass (4.6 MB) | Stop ran 0.27-0.33 ms after the request (cut 0.14 ms); final frame identical to the uncut page | `TURN_CANCEL=0`: Stop ran 428-433 ms later |
| Plain-text pass, longest layout work without input | 7.9-13.2 ms | 39.6 ms before the scan was sliced |
| Back cuts the pass, the navigation (to a server that never answers) is stopped 8 main-loop turns later | new pass 0.12 ms after the Stop; final frame identical to the uncut page | `CUT_RESUME=0`: the stale frame stays (magenta marker in the final capture) |
| Stop at yield 3, frame after 1.5 s (six runs) | 6/6 identical to the uncut page | `CUT_RESET=0`: 0/6 and 2/6 identical in two runs (5 of 6 differed in the sweep) |
| Bookmarks.html, 1,000 entries, 34 folders (NetSurf's format, Latin-1, references) | UI thread 34 ms (tree only); read and parse on the check's thread 6.3-7.1 ms; tree identical to `hotlist_init`'s; NetSurf's own export of it reads back identically | UI thread, rounds 1-4 (`hotlist_init`): 169-173 ms |
| Another window replaces Bookmarks.html (500 entries) while the real front end runs | `parsed=1 fallbacks=0`; UI share 1.05 ms of host wall time | `BOOKMARKS_THREAD=0`: `fallbacks=1`, UI share 2.9-3.2 ms of host wall time |

The 500-entry figures are wall time on the workstation, not the T23 model.

**Frames viewed** (PNG copies in `build/codex/areabrowser5-frames/`):
- `dark-probe-1`, `dark-probe-2`: the dark page moved up, then left, with dark strips.
- `dark-white-probe-1`: round 4's white strip on the dark page.
- `dark-final`: the page after catch-up, scrolled right; NetSurf paints white beyond the root
  box, as in the pre-scrolled reference.
- `wheel-capture-probe-3`: the Wikipedia strips in `#f8f9fa`.
- `resume-final` and `resume-off-final`: the page repainted, and the stale frame.
- `cut-lost-spaces-round4`: round 4's defect, "governmentisland".

**Unit tests.**
- `chrome_cursor_test.c`: every classifier branch, with the real `menu.c` and `controls.c` hit
  tests.
- `nsfb_test.c`: the horizontal wheel is taken; the scan keeps the pass when one command reads
  the layout, and makes no request without a command.
- `profile_test.c`, under ASan/UBSan and ThreadSanitizer:
  - parser cases (format, Latin-1, references, 16 refused shapes, depth);
  - the thread's parse of another window's file;
  - a file not in NetSurf's format left to the UI thread.

### 11.4 Remaining

- **Dialogs** (the Library's Open, the file dialogs) run their commands after the operation; they
  do not cancel.
- **Commands that neither leave nor read the page** (Bookmark, Library, Ctrl+L, New window, link
  and image copy/save) cut the pass. The page keeps its last frame until a new pass completes:
  one more pass of CPU (decision for the lead).
- **Building the hotlist** from the records is still one UI-thread step: 34 ms of the T23 model
  for 1,000 bookmarks, about 17 ms at the window's 500-bookmark cap. Building it in slices would
  need the hotlist hidden (`hotlist_ready` false) while it is built.
- **The horizontal wheel** scrolls the window, not an inner scrolling box, as the vertical wheel
  does.
- **The host twin has no desktop channel:** the yield turn's real chrome repaint, present and
  `DESK_SCROLL` cost are measurable only on CiukiOS.
- **Native layout inventory:** this round adds 50 lexical hits to classify, and 4 classified
  `chrome.c` lines changed (stale). The list is in `build/codex/areabrowser5-nlclass-hits.txt`;
  the other 42 unclassified hits predate this round.

### 11.5 T23 records to read (serial console, at browser exit)

- `[netsurf] async scrolls= px= wheels= hwheels= bar_events= markers= cut_paints= catch_ups= fills= fill= max_us=`
  - `fill` is the colour (RRGGBB) of the last uncovered strip: the page's canvas, not `ffffff`
    on a dark page.
  - `hwheels>0` after tilting a USB mouse wheel during a load.
- `[netsurf] cancels requests= layouts= scripts= paints= pumps= kept_layouts= cut_max_us= max_us= resumes= resume_max_us=`
  - `requests` now also counts right-click menu commands, suggestions, tab closes and shortcuts.
  - `kept_layouts` counts commands that read the layout.
  - `resumes>0` after Back or Enter during a load followed by Stop; `resume_max_us` under one
    frame.
- `[netsurf] profile refreshes= unchanged= adopted= bookmarks= parsed= unparsed= fallbacks= read_max_us= failed= ui_max_us= max_us=`
  - After another window saved a bookmark: `parsed=1 fallbacks=0`.
  - `read_max_us` is the thread's read and parse; `ui_max_us` is the UI thread's tree build.
- `[netsurf] layout slow ... cancelled=1` for a plain-text pass a command cut.
