# Half-Life launcher: boot 167 follow-up

## Round 4 publication and failed activation

[BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
can erase the background before returning. Therefore a displayed resident
primary cannot also be the live paint target: native offscreen allocations
retain acceleration, and the no-offscreen fallback needs a native-format
RAM back buffer with a gated upload. Shared DirectDraw primary reads still
observe the current application frame; this does not authorize premature
GDI writes. Every visible VRAM write obeys the RAM publication invariant.

[WM_PAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/the-wm-paint-message)
runs in a GUI thread, independently of top-level window ancestry. Queue
deferral must include open paints in all visible trees of that thread,
preserving each window's elapsed eligible wait across pauses. Hidden
windows lose their waits; other threads retain independent bounded holds.

[ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
restores registry settings on NULL. Wine 10.0
[apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3633)
updates current state only after driver success. A failed cross-thread
helper activation must retain the old process CDS carrier even when its
lease has been replaced by the live renderer; otherwise subsequent NULL
loses the explicit immediate restore transaction. The read-only Windows 98
Resource Kit chapter 28 (`wrkc28_8.htm`) confirms per-thread Win32 queues
and USER/GDI responsibilities. The 200 ms policy is CiukiOS's requested
publication bound, not a duration prescribed by these sources.

## Sources and implementation decisions

Microsoft's [mouse input overview](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input)
assigns uncaptured mouse messages to the window under the cursor. Its
[window visibility rules](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features)
exclude hidden windows from user input; minimized children retain WS_VISIBLE.
The leased display belongs to the process, not to the hidden renderer HWND.
Ignore an unavailable renderer as an input destination, and preserve the
foreground launcher's route. Keyboard focus remains independent of hit testing.

[BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
validates the update region; [child update regions](https://learn.microsoft.com/en-us/windows/win32/gdi/child-window-update-region)
paint after their parent. A completed paint is progress in a tree's pending
update. The 200 ms escape deadline therefore measures time without progress,
not total time since a page started. Polling alone must never extend it.
Independent completed trees retain the selective publication path of hlmenu5.

The visibility and DC clipping loops walked all 512 reserved slots for each
live control. Bound those candidate scans by the existing `u32_window_end`
high-water mark. Window creation already maintains it; destruction does not
shrink it, so holes and retired HWNDs remain covered. This changes neither
clipping nor paint order. The fixture counts the real loop iterations in
both revisions and times authored resources through the production USER decoders,
owner-draw dispatch, bitmap blits, and resident transport. Wine 10.0
[update_dc](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L854-L870)
also treats visible-region maintenance as state work, outside the GDI lock.

`[user32] paint-work` records inclusive callback time for WM_PAINT,
WM_ERASEBKGND and WM_DRAWITEM when it exceeds one 17 ms frame (48 records
maximum). `[user32] paint-hold` now distinguishes total duration from idle
time. These records are needed to separate application/resource work from
presentation delay on the next T23 trial; host timing cannot establish the
two-frame T23 requirement.

[ChangeDisplaySettingsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexw)
with NULL restores the registry mode immediately. Wine 10.0
[NtUserChangeDisplaySettings / apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3633)
applies that change and broadcasts WM_DISPLAYCHANGE before returning. There is
no timed black-screen grace between this call and a subsequent mode request.
Distinguish an explicit registry restore from an internal replacement of an
active lease: replacements keep the old tuple until the kernel switches it;
an explicit restore returns presentation to the desktop immediately.

A synchronous mode RPC releases USER while it waits. Its previous tuple can
already be retired before the reply arrives. Retained GDI drawing continues
in RAM, but publication waits for the definitive reply; otherwise a delayed
CDS_RESET submits the previous token repeatedly. A per-window pending marker
also refuses a reentrant request through that same window. No release grace
or new black period is introduced by this publication boundary. A locked
pending-request hint avoids a window-table scan in ordinary idle presentation.

The local Windows 98 Resource Kit, chapter 28, `wrkc28_8.htm` (User and GDI),
provides the Windows 9x context. Wine is evidence for API behavior, not a
description of Windows 98's internal implementation.

Host evidence, its limitations, and the next-trial records are recorded in
`build/codex/hlmenu6-report.md`.

## Round 2 review decisions

The [CDS registry restore and CDS_RESET rules](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
apply to the process mode, including intent retained by another renderer.
Clear all of that process's desktop intents only after a successful explicit
restore. A refused reset must retain its old intent, carrier and admitted
tuple. Wine 10.0 [apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3633)
updates current settings only on driver success. Force a reset request without
clearing its rollback snapshot or introducing a release.

[ClipCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor)
is shared input state, with no HWND parameter; [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
hides one window. Retire the hidden window's capture, while preserving clip
and nonexclusive relative input when a visible foreground window shares its
input. Keep their existing owner for later release notifications. Route
uncaptured input against the visible foreground window's coverage, even when
the retained clip belongs to a helper. Wine's
[NtUserClipCursor](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/input.c#L2485-L2513)
also stores a rectangle independently of an HWND.

[WM_PAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/the-wm-paint-message)
is synthesized from each window's update region in its GUI thread.
[BeginPaint/EndPaint](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L1548-L1585)
bracket that window's drawing. Give each open paint its own no-progress
deadline, renewed only by its own new pixels. A thread serially painting a
page has one next queued paint; start that window's deadline when it becomes
the next pending paint, rather than charging controls for time spent behind
an earlier paint. Another thread's paint, or a sibling painting again, cannot
renew the stopped window's deadline. Any expired blocker permits bounded
publication until the tree completes. The leased flush also forwards the
harvested damage at expiry even when BeginPaint remains open; a ready gate
alone cannot publish damage still withheld by the flush loop. A bounded
`[user32] paint-stall` record identifies the window, root, thread, idle time
and whether its paint DC remains open. This supersedes Round 1's tree-wide
deadline renewal, while retaining its progressing-page replays.

The read-only Resource Kit chapter 28, `wrkc28_8.htm`, identifies USER's
window/input management and GDI's bitmap/display work. These API decisions
do not infer Windows 98 internals from Wine's implementation. Round 2 host
evidence and remaining hardware measurements are in
`build/codex/hlmenu6-r2-report.md`.

## Round 3 publication invariant and review decisions

A top-level tree publishes only after all of its visible paint blockers have
finished or individually gone 200 ms without progress. One expired window
does not release another window's hold. Only visible windows own deadlines;
hiding a subtree clears every deadline in it immediately. This invariant was
written before implementation in `build/codex/hlmenu6-r3-report.md`.

Microsoft's [WM_PAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/the-wm-paint-message),
[BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
and [child update region](https://learn.microsoft.com/en-us/windows/win32/gdi/child-window-update-region)
rules describe per-window work dispatched by a GUI thread. A queued sibling
cannot run while that same thread is inside an open paint. Defer that queued
window's deadline, retaining any time already spent waiting, rather than
letting it release a progressing child or resetting a stopped window's bound
on every sibling paint. An expired window is excluded individually, and new
pixels renew only their own window. The root's expiry flag is telemetry,
never blanket permission to publish the tree. Hide clears descendant waits
even after placement has cleared the root marker; minimize and redraw-off
also clear the affected subtree. The window sync path applies the same
cleanup to direct style changes and desktop configuration, before any
deferred sync; they do not have to pass through ShowWindow.

[ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)+hides a foreground window and activates a successor.
[ClipCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor)
is shared input state. Wine 10.0's
[set_foreground_input](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c#L603-L626)
resets clipping only when the foreground input changes. Retire hidden-window
capture while retaining clip/nonexclusive relative state through the actual
successor activation. The existing focus transition then preserves it for
shared input or releases it for different input, including desktop focus.

An inactive CDS helper does not establish that the process mode was revoked:
a renderer may have replaced it with a live tuple. Before a replacement,
snapshot that admitted renderer independently of the logical CDS dimensions.
On refusal, retain an unchanged live renderer and the logical CDS state,
without a release or a rollback to the helper's older dimensions. Revalidate
its HWND/token/generation after the unlocked request. This follows
[ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
and Wine 10.0's
[apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3599),
which updates current settings only after driver success.

The read-only Resource Kit chapter 28 (`wrkc28_8.htm`, USER and GDI) confirms
the Windows 98 per-Win32-thread queue and USER/GDI responsibilities. Wine
corroborates API behavior; it does not specify Windows 98 internals or a
200 ms publication policy. That bound is CiukiOS's requested stall escape.

Round 3 generated schedules, baseline failures, exact host commands and
remaining physical evidence are in `build/codex/hlmenu6-r3-report.md`.
