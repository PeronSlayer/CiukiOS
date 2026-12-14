# Half-Life launcher: boot 167 follow-up

## Round 10 integration decisions

An uncaptured pointer's visibility flags do not select its input recipient.
[Microsoft mouse input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-mouse-input)
assigns messages to the window under the cursor; only
[capture](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture)
changes that routing. The desktop cover test must retain the focused
screen-covering window's COVER route when another window requests a hidden
cursor without capture. Capturing that other window still selects it.
Windows 98 Resource Kit chapter 28, `wrkc28_8.htm`, “User”, confirms USER's
asynchronous routing to the appropriate thread queue; this is not an NTVDM
model.

A failed exclusive GL grant must retain ordinary window presentation.
[Microsoft ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
reports mode-change failure; it does not discard the window's GDI output.
Wine 10.0's
[apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3583-L3610)
commits current settings on success, and its
[window_surface_flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L553-L608)
consumes the window's backing under its surface lock. CiukiOS's composed GL
swap must likewise publish the completed private backing before advertising
its shared surface. The shared-pixel assertion remains: changing it to
inspect only private pixels would conceal a visible-content regression.
Readiness and copying share the GDI transaction. A frame deferred behind
another paint remains queued GDI damage and acknowledges a successful swap;
the existing completion/stall policy publishes it later. A hold is not a
GL presentation error (the existing caption-change regression covers this).
The software-GL completion transaction satisfies only its own queued client
paint for readiness; it does not validate the application's update region.
An open BeginPaint, queued nonclient work, children and other windows retain their
normal holds. A pending nonclient notification on a window with zero client
insets has no pixels outside the completed GL image. The original unpainted
GL-startup sequence and the GDI-snapshot/open-paint sequence both exercise
this distinction. This scoped completion evidence is absent from ordinary
GDI publication.
[Microsoft SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers)
defines success separately from errors and requires synchronization of other
threads' drawing. Treating a queued, completed frame as an error would break
the existing transition from a full-screen window to a captioned window.
Wine 10.0's
[wglSwapBuffers entry](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/opengl32/wgl.c#L852-L879)
forwards buffer swapping to its driver without validating the USER update
region. The scoped client-completion rule above is CiukiOS's implementation
decision for its retained backing, not a claim about Windows 98 internals.

Historical display substitutes predate private backing and already draw
directly into shared pixels. Their host-only publication adapter therefore
has nothing to copy. It preserves those historical semantics for comparison
tests, without a fallback in production USER.
The full Round 5 comparison also exposed an obsolete resident call shape:
its old resident.c cannot provide Round 9's gdi_resident_copy_written to new
bitmap callers. This targeted comparison retains the original resident
body and adapts its success return to the newer status out-parameter in
host-only glue. It preserves legacy reporting and does not qualify the old
API's partial-failure accounting; Round 9 tests that class with its complete
historical engine, matching bridge, private headers and host export table.
Substituting the complete Round 5 engine without its matching USER bridge
is invalid: the current bridge requires newer GDI exports and stays unbound.

## Round 9: stores and damage are separate events

The Round 8 damage callback mixed two different facts. A conservative
stroke/text bound or palette repaint could arrive without a pixel store,
while a failed multi-rectangle native fill/copy could skip the callback
after an earlier rectangle had succeeded. Publication progress now has a
separate exact post-store hook. Damage and repaint notifications retain
their original scheduling/bounds roles without renewing the 200 ms clock.
Successful native pieces are reported before the next fallible operation;
sparse CPU rasterizers report only spans containing actual stores. The
observer runs under GDI's existing drawing lock and never acquires USER.
Readiness and publication remain atomic against drawing.

Research decision: progress follows stores into a window backing, including
stores of the same value and successful pieces of an ultimately failed API.
Neither an API's return value nor its conservative bounds establish that
pixels were written. [Microsoft BitBlt](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-bitblt)
describes destination clipping and a failure return without a transactional
rollback guarantee. [PatBlt](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-patblt)
uses the selected brush; [stock objects](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getstockobject)
include the hollow/null brush and null pen.
[ExtTextOut](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-exttextouta)
clips text to ETO_CLIPPED's rectangle, independently of conservative text
bounds. [UpdateColors](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-updatecolors)
requests palette remapping, which is not a new true-color pixel write here.
Wine 10.0's [DIB blit implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/bitblt.c)
executes ROPs through destination primitives and may allocate intermediates
between operations. CiukiOS observes those destination primitive calls,
excluding temporary/source DIBs, instead of inferring writes from the final
ROP status. Its [text implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/graphics.c)
likewise separates clipped glyph coverage from text bounds.

Windows 98 Resource Kit chapter 28, `wrkc28_8.htm`, paragraphs “Graphics
Device Interface” and “DIB engine”, was read in the lead's read-only
`/home/peronslayer/Desktop/CiukiOS/build/rskt`. It locates primitive and bitmap
output in the DIB engine; this is the Windows 98 context for the accounting
boundary. Modern Microsoft documentation and Wine are compatibility
references, not evidence that Windows 98 used CiukiOS's 200 ms policy.
[CDS(NULL)](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
restoration and the existing mode seam remain unchanged.

The raster audit, before/after comparison, exact host commands and lead-only
reruns are recorded in `build/codex/hlmenu6-r9-report.md` and the requested
`build/codex/hlmenu6-report.md`.

## Round 8 progress at the window-surface write

Publication invariant: no consumer publishes live pixels while a visible
window in the tree or its GUI thread is mid-paint or waiting for paint and
has made progress within 200 ms. Each window owns its progress; hiding clears
it. Readiness and consuming pixels remain one GDI transaction. Progress is
recorded when a clipped write reaches the window backing, regardless of the
DC's origin or whether the DC is in the paint table. Harvesting, polling and
DC release do not create progress or extend its original timestamp.

The Round 7 review found that classic nonclient band DCs bypassed the tracked
paint-DC harvest. SetScrollPos(TRUE) and WM_NCPAINT could therefore expose an
unfinished client paint after its original deadline. Both window-DC acquisition
sites now use one internal owner-binding helper. The common post-write damage
callback records that owner's timestamp under GDI; USER consumes it atomically
when evaluating the existing per-window deadlines. No USER lock is taken by a
GDI callback. CPU ScrollWindowEx records its write at its existing copy boundary.
Synthetic adapters retain their legacy damage-based fallback. No public SDK or
kernel ABI changes are required.

[Microsoft SetScrollPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setscrollpos)
requires the requested redraw, and
[WM_NCPAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-ncpaint)
assigns default frame painting to DefWindowProc and permits custom GetDCEx
painting. [GetDC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdc)
allows common, private and class DC drawing and retention of private/class DCs.
Wine 10.0's
[window_surface_flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L528-L583)
locks the surface while consuming drawing bounds and pixels. The Windows 98
Resource Kit, chapter 28 (`build/rskt/wrkc28_8.htm`, read in the lead checkout),
describes the DIB engine's control of graphics output and USER's thread queues.
These sources support accounting for all surface writes at one boundary;
the 200 ms no-progress limit remains CiukiOS policy.

[DirectDraw GetDC](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-getdc)
locks a DirectDraw surface until ReleaseDC. Here that DC draws into a separate
DIB, rather than a USER window backing. Windowed ReleaseDC then presents via
`ddraw/native.c:window`, whose GetDC and StretchDIBits hit the same USER-owned
write callback. A generated case exercises both stages. Screen/display,
clipboard, memory and metafile DCs do not themselves write a USER window;
their output becomes window progress only when rendered to an owned window DC.

Round 8 coverage and exact verification results are recorded in
`build/codex/hlmenu6-r8-report.md` (also copied to the requested main report).
The clean ASan/UBSan comparison passes 930 cases (918 generated), 26 named
routes, and 4,863 desktop/scanout observations with zero premature pixels
and zero black observations. All 15 comparison groups reject `180a7edb2`,
including the reviewer's 12 combinations individually. Generated variants
also cover CS_PARENTDC and GetDCEx with DCX_WINDOW. Earlier rounds retain
113,400 generated schedules, all 339 Round 6 cases and all 556 Round 7 cases.
LeakSanitizer and H1 remain explicit sandbox exclusions. The USER PE store's
export/census gate additionally reports local clang, lld-link, llvm-dlltool,
llvm-rc, llvm-readobj and llvm-objdump executable hashes differing from the
qualified pins (matching version strings); the pins are unchanged
and the report gives the lead's qualification and rerun commands.

## Round 7 publication transaction and retained-DC progress

The publication invariant covers both damage and pixels: readiness harvest
and the copy/compose of live pixels run under the same GDI drawing lock,
with USER already owned. Drawing falls wholly before that harvest or after
the staged picture. FRAME/SHOW waits remain outside that transaction.
This applies to shared desktop snapshots, resident COPY/WRITE, RAM composition,
buffered-primary swaps and backing retained after CDS(NULL). Native retirement
keeps its existing unbound, frozen candidate. Retained window DC damage renews
only its own window's progress, whether or not the DC has BeginPaint's flag;
ReleaseDC and USER's CPU ScrollWindowEx move follow the same rule.
Failed primary activation also returns its DCs to the original private
source; it never uses the shared snapshot as a rollback destination.

[Microsoft GetDC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdc)
permits drawing through common/private/class DCs and retaining private/class
DCs. [BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
describes the distinct update-region/erase transaction, rather than restricting
all window drawing to its DC. Wine 10.0's
[window_surface_flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L528-L583)
locks a surface while collecting bounds and consuming pixels; its
[idle surface flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L675-L694)
covers output from held DCs. The owner's Windows 98 Resource Kit, chapter 28
(`wrkc28_8.htm`, USER and Graphics Device Interface), supplies the Win32-thread
queue and DIB-engine context. These support the synchronization and retained-DC
decisions; the 200 ms no-progress bound remains CiukiOS policy.

The [CDS(NULL) contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
and [Wine's mode application](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3633)
still govern immediate registry-mode restoration. Round 7 adds no mode delay.
Evidence and exact lead rerun commands are recorded in
`build/codex/hlmenu6-r7-report.md`.

Round 7's ASan/UBSan fixture passes 25 groups, 556 schedules/cases (540
generated), 4,288 desktop/scanout observations, zero premature pixels and
zero black observations. All 25 groups reject `463d1ba1c` at a fixture
assertion. There are 186 actual drawing-lock waits. The generator covers
RAM, native offscreen and buffered-primary transports, normal publication,
composition, post-handoff backing, common/private/class retained DCs,
root/child painters, harvest/release orders and 199/200/201 ms boundaries.
It separately verifies primary-activation rollback on an injected copy
refusal. Stopped paints still escape at exactly 200 ms. The two simulated
threads use the production GDI lock with opt-in fixture thread-id/wait
services; all other fixtures retain native host thread/futex services.

Command: `env ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900s python3 -B -m unittest tests.host.test_hlmenu6.Hlmenu6Tests.test_round7_user`
(exit 0; 142.924 s). LeakSanitizer and the i386 H1 adapter remain explicit
sandbox exclusions; the report supplies their outside-sandbox commands.

All 92 earlier-round/broader verification jobs pass, including the 113,400
Round 3–5 generated schedules, all 339 Round 6 schedules/cases, the full
production USER fixture, GDI concurrency/resident/ROP/row-copy tests and its
PE32 export/instruction audit. A separate fresh desktop replay build passes
and is byte-identical to the cached fixture used in those jobs. The ABI
section passes 5,545 target/native contract checks; its i386 runtime probe
is blocked with status -31, so it uses the supported native fallback after
compiling the i386 oracle. API generation and its consistency check pass.
Exact commands, results and the remaining lead-only checks are in the report.

## Round 6 held DCs and harvest ordering

The publication invariant also covers DCs acquired before lease activation:
every consumer sees the previous complete picture while visible painting
in its tree or GUI thread progresses; a stopped window stops holding after
200 ms and hiding clears its deadlines. Before testing this bound, collect
fresh GDI damage even if its drawing thread could not acquire USER to flush.

[Microsoft GetDC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdc)
documents common, private and class DCs, retained attributes, and the lifetime
of private/class DCs. Wine 10.0's
[update_dc and update_visible_region](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L733-L870)
refresh in-use DC bindings when a window surface changes. CiukiOS therefore
uses the existing GDI surface-move operation, under the GDI lock, to copy
the image and retarget all held DCs together. Lease preparation makes held
DCs private before requesting a mode change; allocation refusal preserves
the admitted mode. DCs acquired during the unlocked grant wait also select
private backing. Windows without held DCs still allocate backing lazily.
Retained lease intent keeps this policy active during deactivation too:
a new window's GetDC must allocate privately before an asynchronous regrant,
and refuse acquisition if that allocation is unavailable.

[BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
can erase before returning. Wine 10.0's
[flush_window_surfaces](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L675-L694)
collects pending surface output; its
[window_surface_flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L528-L583)
locks the surface when consuming drawing bounds. CiukiOS's damage bindings
already have their own lock, so readiness now harvests held DCs before
evaluating progress. This includes other top-level trees: their open paints
can hold queued work on the same GUI thread. Harvesting dispatches no paint
and publishes no pixels. Both normal presentation and native materialization
use this gate, so a failed post-GDI USER try-lock cannot expose fresh partial
painting at CDS(NULL).

Native retirement first copies a stable candidate into private storage,
then harvests progress and evaluates readiness. The DCs still point at the
native image during that decision: a blit occurring after harvest cannot
enter the candidate copied to the desktop. Finally the existing surface
move carries the latest live pixels and retargets the held DCs privately.

[Microsoft ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
and Wine 10.0's
[apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3633)
remain the basis for immediate registry restoration. The read-only Windows
98 Resource Kit `wrkc28_8.htm` describes USER's per-thread input queues and
the 32-bit DIB engine's drawing responsibility. These are API and Windows
9x context sources; the 200 ms publication bound is the directive's policy.

The Round 6 fixture enumerates activation before/after DC acquisition,
root/child painters, common/private/class styles, 199/200/201 ms idle ages,
and harvest before/at handoff, including a paint that expired then resumed.
It observes desktop-readable pixels before and after the restore and checks
that truly stopped painting still publishes at 200 ms. The full Round 1–5
schedule and blit replays remain separate regression gates.
Resident cases assert that their native target is active before the paint
opens. Additional schedules inject real GDI drawing before snapshot capture
and after its readiness decision, at 200/201 ms, on both native transports.
A refused private allocation before activation must send no mode request;
the held DC remains valid and the same request succeeds after allocation
becomes available.

Host verification: the Round 6 comparison test
`env ASAN_OPTIONS=detect_leaks=0 nice -n 19 timeout 900s python3 -B -m unittest tests.host.test_hlmenu6.Hlmenu6Tests.test_round6_user`
passes 339 cases/schedules and 1,653 desktop pixel checks with zero unsafe
or black observations. All 12 case groups reject `20c09be71`. The earlier
fixed fixtures pass 113,400 generated schedules across Rounds 3–5; the full
production USER/GDI/DirectDraw fixture, 256-ROP oracle, 80 buffered-copy cases,
SRCCOPY checks, input/restore and mode-seam regressions also pass. All 78
sequential verification jobs use nice 19 and a 900-second per-job timeout.
Exact commands and results are in `build/codex/hlmenu6-r6-report.md` and its
verification JSON.

One authored-page host CPU timing comparison measured first paint
10.534 ms on `ce92d3f41`, 12.256 ms on Round 6; repaint 6.292 ms and
6.997 ms respectively. Visibility visits fell from 13,824 to 1,107 at
live-slot end 41. This run demonstrates less visibility work, not lower
page CPU time or physical T23 performance. LeakSanitizer and the i386 H1
adapter remain lead reruns outside the sandbox; sanitizer defaults are
unchanged. No image, QEMU or hardware qualification was performed.

## Round 5 desktop handoff and buffered copies

Publication invariant: every consumer, including desktop composition after
CDS(NULL), sees the previous complete picture while any visible paint in
its tree or its GUI thread still holds publication. Each stopped window
stops holding after 200 ms without progress; hiding clears its deadlines.
Releasing the lease does not complete a paint. Retain private drawing
storage across the handoff and publish it only at this same boundary.
The shared desktop surface must therefore be a completed snapshot, never
the live backing of a held paint.

Remember this policy for every top-level window existing during the lease,
including an offscreen page which has not acquired a DC yet; allocate its
backing only when needed. After release, flush must observe queued paints
even when they have no pixel damage. Otherwise a hide/show interval can
lose an eligible wait before another tree's open paint pauses it. Ordinary
windows on the same thread must retain queue-selection metadata on which
a buffered page depends, and deadline wakeups must include that metadata.
Resize carries the completed shared snapshot and the live private image
separately, then retargets held DCs before freeing their old mappings.
ScrollWindowEx modifies the private image during an open paint. Destruction
closes every DC with flushing held before retiring backing; reparenting
retires private backing with the old window wire. Snapshot readback can
discover lost residency before damage reaches the presenter; that refusal
must also invalidate the resident lookup so existing recovery still runs.
Native retirement preserves existing DC damage and adds no drawing of its
own: a full-window repaint would overwrite a newer DirectDraw frame around
a foreground dialog or after an empty BeginPaint. Recovery still requests
its own repaint. A private
XRGB image also survives a switch to an older supported GDI table; publish
it by CPU copy without inspecting the absent v7 copy callback.

[Microsoft SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
preserves valid content unless SWP_NOCOPYBITS is requested. The separate
resize copies preserve each image's publication status as well as its bits.
Private XRGB storage uses the existing mapped-surface service and its
MM_USER_SHARED accounting, rather than enlarging USER's fixed 4 MiB heap.
The private mapping owns its lifetime reference after its unused descriptor
is closed (`src/kernel/proc/surface.c`, surface_map). This follows the
separate display-surface budget in the Win32 personality contract.
[CreateDIBSection](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdibsection)
also distinguishes backing storage from the bitmap descriptor. Allocation
refusal retains live native storage for retry, and a refused RAM GetDC
returns NULL as documented by
[Microsoft GetDC](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdc).

[Microsoft BitBlt](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-bitblt)
defines SRCCOPY independently of acceleration. Wine 10.0's
[DIB copy implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/bitblt.c#L477-L543)
preserves overlapping source pixels. A buffered primary must distinguish
an upload of its own CPU staging from a transfer out of a different bitmap.
An unsupported resident copy falls back to coherent CPU copying; a real
transport error still fails. Read stale front pixels before the CPU copy,
so later readback cannot erase a successfully staged patch.
An overwrite covering every stale pixel needs no old-front readback.
The colour oracle checks the RGB components; Microsoft's classic
[BITMAPINFOHEADER](https://learn.microsoft.com/en-us/previous-versions/dd183376(v=vs.85))
defines the high byte of a 32-bit BI_RGB pixel as unused.

[Microsoft ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
and Wine 10.0's
[apply_display_settings](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/sysparams.c#L3549-L3633)
require the explicit registry restore without a software black grace.
Preserving the completed snapshot lets that restore proceed immediately
without publishing unfinished painting. The Windows 98 Resource Kit,
read-only `wrkc28_8.htm`, identifies the DIB engine's generic drawing
functions and USER/GDI division. These sources support API behavior;
the 200 ms publication policy is the directive's CiukiOS requirement.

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
