# Half-Life menu presentation and input

The implementation follows the directive `docs/directives/fx-hlmenu5.md`.
Host evidence and remaining integration checks are recorded in
`build/codex/hlmenu5-report.md`.

## Sources and implementation decisions

- [Microsoft ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  CDS_FULLSCREEN requests a temporary display mode. It does not create a
  separate window system. Keep the process's GDI windows on that screen.
- [Microsoft ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
  and [Wine 10.0 show_window](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c#L4286):
  repeated shows preserve the visible window; visibility and display ownership
  are separate. Preserve real activation and minimize/restore semantics.
- [Microsoft update regions](https://learn.microsoft.com/en-us/windows/win32/gdi/the-update-region)
  and [WM_PAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/the-wm-paint-message):
  paint invalid visible regions when the queue drains. An obscured pending
  window must not delay publication of the visible window tree.
- [Microsoft MCIWnd playback](https://learn.microsoft.com/en-us/windows/win32/multimedia/automating-playback-for-mciwnd):
  AVI playback draws in a window. Treat the video window like the process's
  other GDI windows, without a desktop handover between frames.
- Windows 98 Resource Kit, chapter 28, `wrkc28_8.htm` (owner's read-only
  extraction): USER routes asynchronous input to the appropriate thread queue;
  GDI manages display output. The shell need not relay input between windows
  belonging to the foreground full-screen program.

Before this change the desktop admitted only the drawable's GUI thread to the
GDI presenter, required one uncovered full-screen window for uncaptured input,
and held a hidden drawable black even when its own menu was visible. These
restrictions are replaced by process-wide GDI presentation and USER hit testing.
The independent OpenGL/GPU console and system-dialog paths are preserved.

The resident raster path follows [Wine 10.0's DIB surface locking and
bounds tracking](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c):
collect CPU raster pieces while a GDI call owns its surface, then upload before
unlock/publication. Engine commands and SetPixel's result are ordering/error
boundaries. This is batching inside one API call, without postponing completed
GDI calls to a timer.

A [selected pixel format](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setpixelformat)
identifies USER's OpenGL window in the existing implementation. The desktop
cannot infer that from CDS_FULLSCREEN. USER therefore stamps that drawable
through the existing, tuple-validated BORROW message even for a direct grant.
This preserves the independent OpenGL console path while GDI pages share their
process's leased screen. This classification is a CiukiOS implementation choice,
not a claim that Microsoft exposes a display-lease protocol.

The 250 ms initial GDI grace was also independent of paint completion. A
completed GDI update now proceeds at normal frame pacing; a selected unrendered
OpenGL front still waits for its renderer. The existing bounded paint hold is
kept for pending visible paints, including a busy foreign thread. Hidden,
disabled-redraw and fully obscured trees cannot extend it. Placement damage
and another thread's presentation obey the same hold, so they cannot publish
an erase between the paints of an update.

The repeated requested=5/requested=1 calls already enter ShowWindow's unchanged
branches. Activation is performed directly by USER's activation functions;
repeated shows of an already active window send no placement or frame traffic.
The bounded show record now includes the caller address for attribution on the
next trial, including a zero value for USER's internal show dispatch.

A frame hold alone cannot protect a visible resident primary: an accelerated
FILL/WRITE changes its pixels before FRAME. A window tree with visible controls
therefore uses the existing accelerated retained window surface, copied to the
front after the visible paints complete. This keeps hardware fills/copies;
a single-window frame blitter still uses the resident primary, and the RAM
primary still uses its existing back buffer. The independent resident model
observes every operation, not just frame submissions, to detect this failure.

Retaining input across an in-place replacement also retains the kernel's
cursor. The desktop's confinement only changes its own cached position.
A smaller mode must clamp the authoritative routed position and enqueue its
new absolute position before subsequent buttons, even without physical mouse
motion. [Microsoft ClipCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor)
confines the position to the screen/clip rectangle;
[Wine 10.0 set_clip_rectangle](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c#L566)
clamps the cursor and queues the resulting mouse move. Reuse the existing
pointer tracker and input ring for that geometry renewal, preserving captures,
unread transitions and ordinary renewals. The tablet path keeps the desktop's
absolute position authority; the resize notification applies to the retained
relative-pointer route.

## Round 2 implementation decisions

[ClipCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor)
defines a screen rectangle, independently of the focused HWND. Wine 10.0
[set_foreground_input](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c#L603)
resets it only when the foreground thread input changes. The desktop already
retains the pointer owner across same-thread activation; the lease route must
read that owner's clip and relative flags while retaining its target window's
coordinate origin.

Microsoft's [BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
and [window regions](https://learn.microsoft.com/en-us/windows/win32/gdi/window-regions)
describe painting and visibility per window, rather than a process-wide barrier.
The presenter's live top-level backing surfaces do not retain a completed image
of a tree during painting. A partial publication may therefore copy only a
completed independent tree's visible pieces, without composing any other tree
underneath it or clearing the front. Uncovered/exposed pixels that require a
holding tree keep the existing 200 ms deadline. This also applies to an
[MCIWnd video window](https://learn.microsoft.com/en-us/windows/win32/multimedia/automating-playback-for-mciwnd).
The selective path requires an established GDI screen and retained, fully drawn
window backing. A new complete composition, direct primary, lost resident
storage or renderer-owned screen keeps the bounded gate: there is no completed
per-tree snapshot with which to reconstruct a holding tree there. The exact
region subtraction defers on overflow, and failed submissions retain damage
for the existing retry path.

The OpenGL BORROW acknowledgement is an internal protocol, not a Windows API.
Like the earlier grant and carrier waits, it drops USER and must revalidate
both the HWND and the active token/generation before returning a lease.

A child's first show must refresh the display cache before any erase, even
under SWP_NOZORDER. Inspection of the Round 2 base found that `set_pos` already
does this through `u32_sync_window`: both its deferred path and `sync_now` call
`u32_display_cache` before `set_pos` invokes the child erase. The strengthened
resident fixture observes from before the first show, explicitly erases gray,
and refuses offscreen storage. This case passes on the base as well, so Round 2
keeps that evidence and adds no duplicate cache refresh. The existing RAM
backing provides the publication boundary when offscreen allocation is refused.
Round 2 evidence is in `build/codex/hlmenu5-r2-report.md`.

The required whole-module modeseam run exposes an existing validation limit:
the Savage lifecycle adapter emits 81,920 nonfatal padding CHECK failures from
`tests/host/savage2d_test.c:779`, while its process gate reports success. The
generated void close callback in `tests/host/fullscreen_models.py` does not
propagate that fixture's failure counter. Neither these sources nor the kernel
changed in Round 2, and this adapter does not link the changed USER/desktop
units. Its padding discrepancy and failure propagation require separate lead
triage; a passing process result alone is not clean padding evidence.
