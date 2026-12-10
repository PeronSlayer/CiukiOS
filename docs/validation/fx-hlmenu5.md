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
