# fx-hlmenu9: synchronous painting and first-show publication

## Research and implementation boundary

The local boot-176 evidence distinguishes two intervals. Lines 1310–1374
cover the intro (mostly WAIT/WORD blocking). The first menu assembly starts
at 1382: the summary at 1420 counts seven parent erases costing 163 ms in a
235 ms page, with only 8 ms blocked. Six validated erases are individually
logged at 1402–1418; the seventh's position is not recorded. The queued
control 74772 is called stalled at
205 ms even though its thread is synchronously erasing other windows.
Lines 1430–1442 show further 19–21 ms erases; 1577 reports 69 ms for a late
paint, while the accumulated hold is already 1549 ms. These are different
measurement intervals, not a 69 ms rendering of the entire menu.

The current scheduler observes open BeginPaint DCs only when a presenter
checks readiness. A complete synchronous erase/paint between checks is
invisible to that accounting: ReleaseDC removes the DC before checking.
The thread cannot service a queued WM_PAINT during that synchronous call.
Account the callback entry and exit, including nested paints, before
deciding whether the queued control had an opportunity to run. Retain the
existing no-progress bound for an open painter and for an eligible queued
control; unrelated threads and ordinary GetDC drawing cannot renew it.

First show has a separate ordering defect: set_pos marks the first-show
clock before synchronous desktop placement, but invalidates the tree only
after placement returns. Internal IPC pumping can flush in that interval.
Keep the initial publication unready until ShowWindow has installed and
erased its update regions. Start the existing ordinary-window escape at
that completion boundary, not during the preceding desktop transaction.
No application-name check, future-exclusive inference or extra delay is
appropriate. The boot-176 desktop first-frame precedes the four initial
owner draws (981–989); cooperative-level/exclusive mode comes later.

Primary sources checked before implementation:

- [Microsoft WM_ERASEBKGND](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-erasebkgnd):
  erasure prepares the invalid region; handling it does not imply that all
  queued child paints have completed.
- [Microsoft RedrawWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-redrawwindow),
  [window styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-styles):
  preserve ERASENOW/UPDATENOW and child/sibling clipping semantics. Repeated
  erases are not grounds for dropping required messages.
- [Microsoft ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow),
  [WM_PAINT delivery](https://learn.microsoft.com/en-us/windows/win32/gdi/the-wm-paint-message):
  visibility and paint completion are distinct; queued paint runs after
  other messages. Showing a window does not predict a future mode switch.
- [Wine 10.0 window.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/window.c),
  [server/window.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/window.c),
  [dce.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dce.c):
  placement, synchronous erase, update-region validation and surface flushing
  are separate operations. CiukiOS's retained-page scheduler must observe
  complete synchronous paint calls, not infer them from remaining DCs.
- [ReactOS winpos.c](https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/winpos.c):
  co_WinPosSetWindowPos performs synchronous erasing before returning and
  preserves SWP_DEFERERASE. This is a compatibility reference, not a claim
  that ReactOS uses the Windows 9x kernel architecture.
- [Microsoft SetCooperativeLevel](https://learn.microsoft.com/en-us/previous-versions/ms785063(v=vs.85)),
  [Wine DirectDraw](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/ddraw.c):
  an application obtains exclusive level before changing mode; the HWND
  already exists. Neither promises that a previously explicitly shown
  ordinary window is invisible until an unknown future mode request.
- [Microsoft DirectDraw Lock](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-lock),
  [Microsoft Q125867](https://helparchive.huntertur.net/document/39021),
  [Microsoft Win98/ME DDK Q282028](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/282028):
  Win16Mutex protects non-reentrant thunks; surface locking and file I/O
  impose specific lock-order constraints. Do not equate every WORD wait
  with that mutex or remove CiukiOS object-lifetime protection.
- Microsoft Windows 98 Resource Kit, chapter 28, local read-only
  `wrkc28_8.htm`: USER and GDI are mixed 16/32-bit components, with
  CPU-intensive GDI work in 32-bit code and per-thread Win32 message queues.

The raw DDK manual is not present in the supplied evidence; the DDK-specific
Microsoft knowledge-base article above is the primary-source DDK guidance
consulted. No NT display-driver documentation is substituted for Win98 DDK
internals.

## Limits of the old trace

Boot 176 predates hlmenu8's per-object wait diagnostics. It has neither a
WORD address nor a WAIT dependency/owner for the 2540 ms wait at line 1878.
Page faults are process-level counts, not per-fault elapsed time on tid 84.
CPU samples identify running code, not the owner of a lock while blocked.
The activity remainder includes runnable scheduling delay and interrupt
time; it is not evidence of a particular timer or kernel lock. Preserve
those distinctions in the implementation report and next-trial criteria.

## Implementation and replay

USER tracks synchronous WM_PAINT, WM_ERASEBKGND and WM_DRAWITEM entry and
return through the common ANSI/Unicode invocation path. Existing queued
deadlines pause while another paint on the same thread runs; no queued
window is nominated merely by entering a callback. Open callbacks remain
visible to readiness checks after EndPaint, and destroying the callback's
window still resumes the thread's queued deadlines at return. First-show
placement has a scope that ends on every return path, including refusal or
window destruction; a nested hide/show cannot release an outer scope.
It prevents publication during placement and starts
the existing ordinary-window escape when the synchronous show finishes.
The 200 ms no-progress limit is unchanged.

New bounded diagnostics supplement hlmenu8's existing global `wait-object`
and page `paint-wait` records:

- `first-show` measures the initial visibility/placement scope in `set_pos` independently of
  the later eligibility deadline, with start/end, visibility and suppression.
  It reports scopes of at least 50 ms, at most twice per second. Together
  with desktop first-frame timestamps it separates that scope from later
  queued painting. It includes synchronous erasure/position callbacks but
  excludes earlier ShowWindow callbacks; it is not placement-only cost or
  the elapsed time of the whole public API. The endpoint precedes record
  emission, while publication stays guarded until emission returns. The
  later first-frame interval therefore also includes diagnostic admission;
  the paint deadline does not charge that admission as an eligible turn.
- `paint-time` shares the four-page-per-second gate and records the owner
  thread's CPU/blocked accounting interval, fault-service count and elapsed
  time, blocked time within faults, and any open wait's kind/object/peer and
  scheduler dependency. Endpoints are sampled before logging. The residual
  is named `unaccounted_ms`, not claimed to be runnable time.
- Private per-task `ua_fault` counters measure actual fault service,
  including nested/failed attempts and a fault open across a page boundary.
  These include anonymous/COW/device faults; they do not prove disk access
  and do not count every demand resolution done by kernel copies.
- USER `lock-wait` names the first observed owner and lock address after a
  contended acquisition of at least 50 ms; at most two records per second
  with suppression counts. Its polling Sleep previously appeared only as
  Sleep in the kernel activity trace. The first owner is an observation,
  not a claim that ownership stayed constant throughout the interval;
  `4294967295` is USER's existing handoff sentinel, not a thread ID.

The host replay follows the logged show/erase/owner-draw order, including
the late Load control and animation child. It uses authored pixels and an
authored static child for animation readiness. Seven erase durations sum
to the measured 163/235 ms first fragment; the unlogged split and position
of one callback are explicit stress inputs (both first and last placement
of that unlogged callback are tested). The 1152 ms first-frame latency
is stressed as slow placement, not attributed historically to placement.
The test verifies zero intermediate visible frames and one completed frame
on RAM and native transport. It is not a replay of every instruction or all
three seconds on the T23, and cannot prove that the historical 2540 ms wait
has disappeared.

Host replay results and exact lead reruns are recorded in the local
`build/codex/hlmenu9-report.md`. Raw logs and private resources stay untracked.
All 41 applicable host methods pass after the documented test-oracle
corrections; the i386 H1 method is skipped under the sandbox restriction.
The final nine-case base/fixed replay checks zero startup damage before the
initial owner draws and one complete RAM/native menu frame with expected
pixels. LeakSanitizer/H1 and T23 acceptance remain lead validation items.
