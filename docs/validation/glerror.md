# Full-screen renderer error recovery

Research and implementation record, 2026-12-02. Host evidence only; the lead
owns image and trial qualification.

The upstream Quake III [GLimp_Shutdown](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c#L1389)
unbinds/deletes the context, releases its DC, hides/destroys its window, then
calls ChangeDisplaySettings(NULL, 0). It returns early if qwglMakeCurrent is
absent. [Com_Error](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/common.c#L218)
calls CL_Shutdown on its fatal path before Sys_Error.
[Sys_Error](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c#L106)
sets the console error text, shows the console and stays in GetMessage until
Quit. [Sys_SetErrorText / Sys_ShowConsole](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_syscon.c)
create the error static, destroy the input Edit and show the existing console.
An error console therefore does not imply process exit.

Microsoft documents [ChangeDisplaySettingsA(NULL, 0)](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
as restoring the default display mode. DirectDraw
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
restores the original primary hardware mode;
[SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel)
defines NORMAL as ordinary windowed operation and NOWINDOWCHANGES as prohibiting
DirectDraw's automatic minimisation/restoration. These references document API
semantics; current Microsoft pages are not independent Windows 98 SE execution
evidence. The locally read Windows 98 Resource Kit, chapter 12 `wrkc12_1.htm`
(DirectX), describes DirectDraw's access to display memory; chapter 25
`wrkc25_5.htm` (Win32-based Applications) describes private address spaces,
separate message queues and automatic cleanup. It does not specify CDS helper
windows or an activation rule for an unowned same-thread error console.

## Repository comparison and decision

Second-review continuation, 2026-12-02: Mesa 7.11.2's
`src/mesa/drivers/dri/savage/savageioctl.c` treats failed command submissions
as fatal; `savage_xmesa.c` normally waits for the DRI hardware lock before
submitting. See the [upstream Mesa 7.11.2 source archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/).
The copied-device boundary must absorb temporary composition refusals, discard
covered rendering, replay retained texture images and invalidate driver state
before resuming on the same tuple. Context close remains legal while composed.
USER must identify borrowers independently of activation/visibility; the
desktop keeps CDS origin after handoff and reselects surviving members after
destruction. CDS activation uses process identity; DirectDraw retains its
existing thread activation policy. Composed animations/tooltips use ordinary
frame deadlines, including when damage has drained. These decisions implement
the directive's existing policy; they add no new mode-reset trigger.

USER's CDS mode is held by an off-screen STATIC helper. A real GL drawable can
borrow its tuple, but a failed initialisation can destroy the drawable before
the borrow. Previously only an explicit CDS reset or a borrower release retired
the helper's lease; destruction without a borrow did neither. Borrower
destruction released the tuple but retained the process mode record and helper.
The requested last-full-screen-window rule applies to both paths: destroying
the last unowned popup at the mode's origin and size, or the last drawable
which borrowed its helper, resets the process mode and helper as well as the
lease. A borrower still counts after moving/resizing. Child/helper/dialog
destruction must not reset it; another live drawable preserves the mode and
shared tuple. Explicit release and reset remain idempotent. Private helper
teardown uses USER's internal cleanup, including across GUI threads, and
rechecks its handle after the release wait.

The retained-window failure is covered by the lead decision in
`docs/directives/fx-u13glerror.md`: any visible session window above the
leased drawable, or a hidden/minimized drawable, suspends direct presentation.
The desktop composes in the held CDS mode; returning the drawable to the top
resumes direct presentation with the same tuple. Only reset, destruction and
process exit restore the desktop mode. This supersedes the previous unresolved
console-policy paragraph. Upstream's early return and console message loop
justify testing retained windows separately from renderer teardown. The
Resource Kit sources above establish resource/message-queue behavior, not
this project's delegation mechanism.

The desktop tracks the actual drawable separately from the private carrier.
Its foreground GDI peer shares the retained drawable's effective stacking band,
so a topmost game cannot bury its own activated console; requested styles stay
intact. USER mirrors that effective visibility for WM_PAINT and excludes the
retained drawable from the foreground peer's sibling DC clipping. Microsoft
[GetDCEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdcex)
defines sibling clipping by which windows are above the target; USER's local
requested topmost ordering cannot substitute for the desktop's actual scene.
Any visible session window above the drawable, or a hidden/minimized
drawable, triggers composition. The presenter callback retries busy transitions.
The composition surface follows the current mode before its first frame, and
ordinary desktop pointer/input routing replaces the exclusive mouse route.
Capture, relative motion and cursor hiding are released when composition starts.
This changes the leased-pointer expectation of the same-thread activation test;
its non-leased same-thread capture coverage remains intact. Existing Alt+Tab
deactivation, restore and regrant paths remain covered by the desktop suite.

`W32_DISPLAY_COMPOSE` (8) uses the existing 80-byte record in the identical
kernel and SDK headers: desktop-only PID/token/generation authentication,
`first=1` to compose, `first=0` to resume, no surface/mode/address/count payload.
The ABI oracle pins the new constant. Transition exclusion covers frames, DAC
and hardware gamma work. Paused application frames/3D submissions return EAGAIN;
the DRM tuple remains live so its context is not reaped. Authenticated DRM
OPEN/CLOSE may create/retire a private context while composed; they cannot
submit scanout work. Mesa absorbs suspension for replay-capable drivers before
upstream ioctl error handling, discards covered commands, keeps texture RAM
images, and probes the same tuple with AGES through the presentation fence.
Resume replays texture granules and resets driver state/fences without OPEN
or a mode switch. A revoke while paused still follows the ordinary lost-device
path. The desktop uses the
mode's identity colormap while composing; indexed palettes and hardware ramps
are restored on resume. The first resumed frame is whole. The first-frame
watchdog waits while composed; the desktop explicitly checks retained tuple
liveness even though framebuffer queries now succeed. Reset/exit drains any
desktop frame before restoring the saved mode, retaining retry state on busy.

USER's `DESK_V3_LEASE_BORROW` association (action 3, pinned in the ABI oracle)
names the actual borrower even when initially hidden. It neither switches
mode nor activates a window. The desktop validates process/layout authority,
keeps explicit membership across geometry changes, clears a deleted identity
and selects a surviving member (visible members first). The one-time focus
handoff no longer erases CDS origin. A console on another GUI thread of that
process composes without DirectDraw's focus-thread revoke/minimization;
ordinary DirectDraw leases retain that policy. Composed animations, tooltip
fades, pointer trails and carets receive the normal scheduler deadlines. Motion
uses the compositor's frame phase, matching `wt/u13anim`'s scheduling change.

USER records CDS drawable membership independently of geometry, including
mixed-size/depth independent grants and moved holders. The complete automatic
reset sets `cds_mode.changing`, preserving any enclosing transition state across
wire waits. A deterministic two-thread fixture pauses the release response and
proves that a concurrent CDS change is refused until cleanup finishes. The
Savage owner bridge now supplies the internal helper teardown adapter.

Host regressions cover the retained-window early-return sequence, console
pixels and real desktop keyboard/mouse routing, pause/resume without a mode
change, hidden drawable and process disconnection. The production presenter
adapter checks the same sequence against kernel presentation authority and
mode restoration. Production USER/GDI/WGL exercises destruction before reset
and without reset, a retained live context, Copy/Clear clipboard/text effects,
and mouse/keyboard Quit events delivered through the transport to WM_QUIT.
The kernel fixture separately verifies process-exit restoration; the USER
fixture models exit with internal window teardown rather than exiting its
whole test runner. Exact commands/results and lead reruns are in
`build/codex/u13glerror-report.md`.

The second-review regressions use real WGL/Mesa command submissions through
the production kernel presentation controller, with mode/MMIO at host seams:
three composed frames with Clear/triangles/Flush/Finish/Swap, no hardware work,
texture replay and same-tuple resume, first bind while composed, context close
and revoke while composed. The USER/WGL fixture creates its retained drawable
hidden and verifies the borrower notification before any activation. Both the
desktop and presenter adapter cover two borrowers, destruction of the tracked
background borrower, console pixels and surviving-member resume. Explicit GUI
thread IDs exercise the consumed-handoff case. The original second-review
scheduler test checked deadline selection with manual animation ticks. The
third-review regression replaces it with production turn and frame dispatch: only clock/poll timeouts are modeled. Shell ticks and
heartbeat dispatch create animation/tooltip damage; the compositor draws,
presents, drains damage and advances frame phases. Assertions observe animation
image pixels and completion, plus hover-created tooltip fade steps and changing
composed pixels, without input or unrelated timer wakes.

## Third-review corrections and source comparison

The [Mesa 7.11.2 upstream release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
matches the vendored `savageioctl.c`: EVENT_EMIT returns a count later used by
EVENT_WAIT, whose error is fatal. The kernel's Savage verifier reserves every
count with a zero low word. The Savage wire adapter uses nonzero virtual tag
`0x10000` for completed, discarded work, and consumes its waits locally even
after presentation resumes. This tag never reaches the kernel. A deterministic
real WGL/Mesa regression resumes after a suppressed EMIT, before its WAIT.

DRM CLOSE keeps the copied-device owner until transient EAGAIN/EBUSY ends,
yielding between attempts so the independent presenter transition/frame can
finish. Deterministic production presenter regressions block each operation
on another thread, observe the refused CLOSE while the client is live, finish
the operation, then verify client retirement and a new OPEN on the same tuple.
Frame admission's EBUSY is also absorbed before upstream rendering/fence error
handling, including fences emitted during context destruction.
This follows the kernel's existing retryable admission and DRM client exclusion,
without weakening tuple authentication. Windows 98 Resource Kit `wrkc25_5.htm`
(Win32-based Applications, read in place) describes per-thread resource cleanup
at exit; freeing only the userspace owner is insufficient.

An independent render layout requested during CDS carries an explicit CDS-origin
request bit, distinct from DirectDraw's KEEP_WINDOW. Origin survives
reactivation, including the carrier's handoff identity. An independent holder
stays its own drawable even when a prior carrier has old borrower records. The
[ChangeDisplaySettings documentation](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
and the lead's retained-mode decision apply equally to these layouts.
[Quake III Sys_Error](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c#L106)
still owns the console message loop after a retained-renderer error; no new
teardown assumption is introduced. The scheduler regression runs the heartbeat
and frame dispatch used by main, with only a modeled clock/poll timeout, and
observes actual presents, drained damage, frame phases and tooltip pixels.

## Trial check

Third-review host checks include the complete Savage owner battery, real
Mesa/WGL fence/resume and transient-close races, kernel presentation, USER
input, the desktop's production presenter adapter, and animation/reveal,
wallpaper and footprint
checks. LeakSanitizer and the i386 H1 adapters require the lead's outside-sandbox
reruns listed in the report. An additional `RenderTests.test_shared_transport`
audit fails five fence-yield/reset assertions in `savage3d_transport_test.c`;
its fixture/driver/header inputs are unchanged by this continuation. Its
fixture does not include `core/render3d_transport.c`. This separate integration
failure remains recorded; no Savage timing behavior or assertion was changed
to conceal it. The lead also owns the package diary/index and image/trial gates.

`glerror-q3-console-recovery`: on the canonical trial image, reproduce the
owner's Quake III startup failure using the local trial installation. Check
that the console is composed in the retained CDS mode, Copy/Clear work, and
Quit accepts mouse and keyboard input and restores the desktop mode without
reboot. Record whether CDS
restore and drawable destruction actually occur. Repeat with an authored
full-screen fixture that restores then destroys, destroys without restore,
uses DirectDraw RestoreDisplayMode / DDSCL_NORMAL, and faults while exclusive;
the system crash dialog must be visible and operable. Do not copy private game
data into tracked fixtures. The report lists host evidence and remaining trial
and outside-sandbox checks.
