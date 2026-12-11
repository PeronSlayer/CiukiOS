# Half-Life launcher: boot 167 follow-up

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
