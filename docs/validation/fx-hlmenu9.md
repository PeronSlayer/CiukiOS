# fx-hlmenu9: synchronous painting and first-show publication

## Round 3 review decisions

The review of `4a7c29565` found that EndPaint can run the last flush
while its caller still counts as a painter. The callback then retires
without offering the completed tree to either presenter. Microsoft
[synchronous drawing](https://learn.microsoft.com/en-us/windows/win32/gdi/synchronous-and-asynchronous-drawing)
and [UpdateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-updatewindow)
describe an immediate update. Wine 10.0 [UpdateWindow](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/user32/win.c)
uses UPDATENOW with ALLCHILDREN. Its [update_now](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dce.c)
dispatches the pending paints synchronously. Retry retained damage when
the blocking callback or paint DC retires, even within the pacing interval.
The same readiness checks must still protect unfinished siblings and
outer painters. Respect the single refresh of [EndDeferWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enddeferwindowpos).
[EndPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-endpaint)
releases the paint DC. [ValidateRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-validaterect)
and [ValidateRgn](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-validatergn)
can remove the last outstanding update without a paint callback. Offer
already drawn pixels at those boundaries too, without generating a paint.
The historical idle test assumed a second UpdateWindow within 17 ms
would wait for the next message operation. Round 3 explicitly requires
completion even when that operation never comes. Exercise both synchronous
updates immediately and retain the idle and pre-wait coalescing tests with
ordinary GetDC/ReleaseDC damage in the same frame interval.

The full-drag regression measured five early damage packets per step
when the retry ran during child layout. DefWindowProc dispatches
[WM_SIZE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-size)
from WM_WINDOWPOSCHANGED. Include that layout in the resize step, then
publish after the final redraw and before the desktop acknowledgement.
Position and redraw batches that can call application code hold only
the affected roots. Nested operations preserve the outer deadline.
Keep the existing 200 ms escape for a stalled callback.

Wine [window placement](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/window.c)
and ReactOS [WinPos](https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/winpos.c)
each process show/erase before the final position notification. A nested
show can therefore complete before its caller. Separate the outer
diagnostic scope from paint eligibility. Arm the first visible update
once, including a nested placement, before activation or erase. Preserve
the ordinary 200 ms escape and the separate progress rule for leased
pages. Do not infer a future exclusive request from ShowWindow.

The serial admission loop in `src/kernel/core/serial.c` can sleep. The
page timing, per-wait and summary records share the same kernel path.
Freeze their values at publication, retire the live attribution slot
immediately, then emit the bounded snapshots after USER release. Keep
USER text and typed UI diagnostics outside the lock too. This applies
the lock dependency reasoning of [Q125867](https://helparchive.huntertur.net/document/39021)
and [Win98 DDK Q282028](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/282028)
to CiukiOS's own separate lock. Microsoft's [cooperative level](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
and [display mode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode)
contracts, [Wine DirectDraw](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ddraw/ddraw.c)
and [ReactOS cooperative-level checks](https://doxygen.reactos.org/de/da2/ddraw__setcooperativelevel_8c.html)
support keeping the existing DirectDraw ordering. Microsoft describes
[Win9x painting stalls with a locked DirectDraw surface](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/directx-9-frequently-asked-questions).
The historical trace supplies no evidence of that dependency at the
first partial frame.

The USER to GDI bridge can also take a contended GDI lock, report a
slow raster operation or finish a conversion. Bind a value-only callback
beside the existing GDI unlock hook. It must never acquire USER from GDI
or perform a loader lookup. A contended acquisition marks the thread's
WORD diagnostics for delayed output until the same outer release.
Conversion counters still close at the end of the blit. Defer only
serial output, retaining the existing wait and conversion budgets.
Message waits already suspend USER before entering the kernel.

## Round 2 review decisions

The review of `4591673dc` found an unbounded first-show scope and blocking
diagnostic admission under USER. These decisions supersede the scope and
diagnostic-admission descriptions below; the boot-176 findings remain valid.

[Microsoft synchronous drawing](https://learn.microsoft.com/en-us/windows/win32/gdi/synchronous-and-asynchronous-drawing)
requires UpdateWindow/RedrawWindow to draw immediately, including when a
position-change handler subsequently enters a modal loop. Wine 10.0
[set_window_pos](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/window.c)
and ReactOS [co_WinPosSetWindowPos](https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/ntuser/winpos.c)
perform the initial synchronous erasure before WM_WINDOWPOSCHANGED and
the following location notification. Finish the first-show setup scope
at that boundary, before application position/WinEvent callbacks. Start
the existing 200 ms escape when placement has installed the initial update
regions, before activation or erasure can run application code; check it
even while setup is pending. Placement before those regions exist is not
an eligible paint turn. Once they exist, the setup flag no longer blocks
a completed tree: even a WM_ACTIVATE handler that paints and enters a
modal loop can publish immediately. The later scope endpoint still times
initial erasure. Do not renew that absolute deadline on scope exit
or diagnostic admission. This preserves the slow-placement startup replay
without holding an initialized window behind a modal callback or stalled
initial painter.

The actual diagnostic transport reaches
`src/kernel/core/serial.c:serial_evidence_begin`, whose capacity wait can
sleep. Queue value-only lock-wait/first-show snapshots under USER, then
detach a fixed-size batch and release USER before formatting or output.
Keep the two-records-per-second budget per type, suppression counts and
fixed endpoints; bound queue capacity and each release's output count.
Recursive unlocks must retain the batch; outer unlocks (including the
inline guard) and suspension must detach it. Output must preserve LastError
and tolerate a GUI call reentering during serial admission. This follows
the lock-dependency discipline in Microsoft's
[Win16Mutex article](https://helparchive.huntertur.net/document/39021) and
[Win98/ME DDK Q282028](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/282028),
without identifying CiukiOS USER with either historical mutex. The local
Resource Kit `wrkc28_8.htm` was rechecked: Win32 threads have separate
message queues, while Win16 applications share one. No scheduler,
DirectDraw, clipping or background-erasure policy change is justified by
these review defects.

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

The directive base's scheduler observes open BeginPaint DCs only when a presenter
checks readiness. A complete synchronous erase/paint between checks is
invisible to that accounting: ReleaseDC removes the DC before checking.
The thread cannot service a queued WM_PAINT during that synchronous call.
Account the callback entry and exit, including nested paints, before
deciding whether the queued control had an opportunity to run. Retain the
existing no-progress bound for an open painter and for an eligible queued
control; unrelated threads and ordinary GetDC drawing cannot renew it.

In that base, first show has a separate ordering defect: set_pos marks the first-show
clock before synchronous desktop placement, but invalidates the tree only
after placement returns. Internal IPC pumping can flush in that interval.
Keep the initial publication unready until ShowWindow has installed and
erased its update regions, subject to the existing ordinary-window escape.
Start that escape after installing the regions and before activation or
erasure, not during the preceding desktop transaction.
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
placement has a scope that ends before the final position/WinEvent callbacks
and on every earlier return path, including refusal or window destruction;
a nested hide/show cannot release an outer scope. It prevents publication
during placement. Once the initial updates exist, the ordinary-window
escape also bounds activation and initial synchronous painting; completing
the scope never renews that deadline.
The 200 ms no-progress limit is unchanged.

New bounded diagnostics supplement hlmenu8's existing global `wait-object`
and page `paint-wait` records:

- `first-show` measures the initial visibility/placement scope in `set_pos` independently of
  the later eligibility deadline, with start/end, visibility and suppression.
  It reports scopes of at least 50 ms, at most twice per second. Together
  with desktop first-frame timestamps it separates that scope from later
  queued painting. It includes initial synchronous erasure but excludes
  the final WM_WINDOWPOSCHANGED/WinEvent callbacks and
  excludes earlier ShowWindow callbacks; it is not placement-only cost or
  the elapsed time of the whole public API. The endpoint precedes record
  emission, which occurs only after USER release; publication and its
  absolute escape no longer wait for serial admission. A completed tree
  painted by an activation callback can publish before this setup scope
  ends; neither record order nor first-frame minus scope-end is a general
  measure of queued-paint latency.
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
  Both USER diagnostic types share four fixed value-only queue slots,
  detached before an outer unlock or suspension publishes its lock release.
  Formatting and emission run afterward, at most four records per release,
  and preserve LastError across reentry. Overflow joins the per-type
  suppression count; two successful captures per second per type remain
  the rate budget. Recursive unlocks do not drain the queue.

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
Round 1's 41 applicable host methods passed after the documented test-oracle
corrections; the i386 H1 method is skipped under the sandbox restriction.
Its final nine-case base/fixed replay checked zero startup damage before the
initial owner draws and one complete RAM/native menu frame with expected
pixels. LeakSanitizer/H1 and T23 acceptance remain lead validation items.

Round 2 validation: 42 applicable host methods pass, with the single
prescribed H1 skip. The final five-method hlmenu9 rerun passes all nine
original base/fixed replays plus seven review cases against Round 1:
activation/position/WinEvent callbacks that paint and enter a real modal
loop; an initialized first painter still open at 199/200 ms; first-show
and lock-wait output with another host thread acquiring USER during slow
admission; and queue budgets, recursive/inline release, suspension and
LastError preservation. Activation is supplied as the actual desktop v3
notification during the initial activation RPC. Every review case fails
on `4591673dc` for its expected defect and passes fixed. The full hlmenu6–8
and general USER/GL checks, 129 previous schedules, kernel fault/page
attribution and Wine symbol-namespace check pass. Exact commands,
intermediate fixture corrections and outside-sandbox reruns are in the
local report above. Hardware acceptance remains a lead qualification item.
