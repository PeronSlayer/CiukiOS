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
