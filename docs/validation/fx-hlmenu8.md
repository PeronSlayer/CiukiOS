# Half-Life menu: boot 176 investigation

## Sources and implementation constraints

- Microsoft, [Animation Control Styles](https://learn.microsoft.com/en-us/windows/win32/controls/animation-control-styles): the pre-v6 control uses a worker thread unless `ACS_TIMER` is set. `ACS_TRANSPARENT` uses the first frame's upper-left colour and the parent's `WM_CTLCOLORSTATIC` response.
- Wine, [comctl32/animate.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/comctl32/animate.c), `ANIMATE_PaintFrame`, `ANIMATE_TransparentBlt`, `ANIMATE_AnimationThread`: decompression, SetDIBits, mask, two SRCANDs, SRCPAINT, final copy; the control critical section protects its stream state. Its event wait follows the drawing transaction.
- Wine, [msvfw32/drawdib.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/msvfw32/drawdib.c), `DrawDibDraw`: retained decoding state and a memory DIB, followed by StretchBlt. Microsoft [DrawDibDraw](https://learn.microsoft.com/en-us/windows/win32/api/vfw/nf-vfw-drawdibdraw) specifies repeated/update frames separately from new input.
- Wine, [dibdrv/primitives.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/primitives.c), [dibdrv/dc.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dibdrv/dc.c): format-specific rows, conversion tables, surface locking. ReactOS [animate.c](https://github.com/reactos/reactos/blob/master/dll/win32/comctl32/animate.c) uses the same worker/critical-section/event structure. These are implementation references, not proof of Windows 98 internals.
- Microsoft Windows 98 Resource Kit, chapter 28, *Core System Components*, local `build/rskt/wrkc28_8.htm` in the lead checkout: CPU-intensive GDI functions use 32-bit code; much of USER remains 16-bit. The DIB engine supplies optimized generic drawing for 1/4/8/16/24-bit devices. The book does not establish that all GDI conversion work shares USER's lock.
- Microsoft [KB Q125867, Understanding Win16Mutex](https://helparchive.huntertur.net/document/39021) (archived original Microsoft article): the shared lock protects entry to non-reentrant 16-bit components through thunks; a preempted holder can block another Win32 thread. Microsoft [KB Q147256](https://helparchive.huntertur.net/document/109010) distinguishes explicitly system-memory DirectDraw surfaces from video-memory Lock/GetDC. Neither article defines CiukiOS's process-local GDI object lock as equivalent to Win16Mutex, nor licenses dropping object lifetime protection during arbitrary bitmap access.
- Microsoft [Using Windows](https://learn.microsoft.com/en-us/windows/win32/winmsg/using-windows), [UpdateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-updatewindow), [SetCooperativeLevel](https://learn.microsoft.com/en-us/previous-versions/ms785063(v=vs.85)): ShowWindow precedes the initial client paint; UpdateWindow sends WM_PAINT directly. Exclusive cooperative level is a later operation and may resize the window. There is no documented rule suppressing a game window before that operation, nor evidence here of Half-Life's exact pixels on Windows 98.

Repository inspection: USER releases its lock in `unicode.c:invoke_proc` before calling application/control procedures. GDI guards whole exported drawing calls, including conversions. The boot 176 activity records encode only operation/action/duration, not an address, handle, object type or owner. Consequently `WaitOnAddress:264` cannot retrospectively be identified as GDI, heap, loader or a control critical section; `Wait:257` cannot retrospectively be identified as an event, thread join, message wait or mutex. Profiler samples identify executing conversions, not the owner of another thread's wait. Any more specific attribution requires new diagnostics and must be reported as a hypothesis until measured.

Keep the 200 ms paint bound unchanged. Preserve output pixels and unsupported-layout fallbacks. Cache a transparency mask only where the animation stream knows both the decoded frame bytes and the key are unchanged; pointer identity alone does not establish this for DIB sections or decoder delta frames. Do not release GDI's object-lifetime lock around a conversion without protecting the source/destination objects and concurrent DC mutations.

See `build/codex/hlmenu8-report.md` for measured results and remaining acceptance work. Raw game logs stay local.

## Diagnostics added for a subsequent capture

`paint-wait` groups completed waits overlapping a page by operation, address
or handle, type, observed owner and expected value. `object` is an address
for WORD and a handle for WAIT. A WORD has `type=0 owner_tid=0`: its expected
word is retained separately and is not presumed to be a thread id. Resolve
the address with the map of the DLL actually installed. The GDI lock and
NTDLL critical-section owner words do contain thread ids, but a generic
WaitOnAddress does not promise that. A typed mutex has an observed owner;
a thread wait names the joined tid. An event has no owner. Message-only
waits use object zero and queue type. Wait-any alternatives and wait-all
dependencies can overlap; their sum is not total blocked time. The existing
page summary still supplies that total. The eight-entry detail table reports
overflow explicitly. An open wait at publication is included in total blocked
time, but does not yet have a completed detail record.
`wait-object` also reports waits of at least 50 ms outside a page, at most
two per second per thread, with explicit suppression. This covers waits
after a click but before a new hold/page begins, including the class of
the unexplained 2540 ms boot 176 wait.

`[gdi32] conversion` groups large (at least 4096 pixels) row copies, 16-bit
mono masks, mono expansion and common RGB565 ROPs by calling tid. User and
kernel ticks come from the task accounting at conversion entry/exit, excluding
blocked time and time runnable off CPU. Wall time is separate. Accounting
includes the diagnostic boundary overhead and has the scheduler's millisecond
resolution. Reports run once per second per active thread, with a final
completed-call tail at process exit. Nested measurements count only the outer
conversion. The fixed 64-thread table reports dropped records explicitly.

`[win32] frames` names the Animate hwnd or DrawDib stream handle and reports
frames, average microseconds, maximum milliseconds, mask hits, and decoded
source dimensions/depth. Each stream emits once per second and at close;
the kernel admits 16 summaries per second per process and reports suppression.
Frame timing includes decoding and frame drawing for DrawDib. Animate
includes its read/decode preparation on the worker path and painting;
WM_PAINT replays count painting alone. These are wall costs; GDI CPU time
is recorded separately.

## Acceptance status

The host conversion and cache checks exercise production paths and compare
the immutable directive base with the changed engine. They do **not** close
the startup or complete-page requirements. No boot 176 replay proving those
two requirements is claimed. In particular, assigning each historical
`WaitOnAddress` to the GDI lock, or replacing its measured waits with a
synthetic conversion budget, would repeat the unsupported sequence modelling
the directive rejects. USER lock scope, GDI object lifetime locking and the
200 ms publication deadlines remain unchanged pending a measured cause.

## Round 2 review corrections

The three review fixes preserve the current publication and locking policy.
[Wine conversion primitives](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/dibdrv/primitives.c)
pack channels through `put_field`; that encoding differs from the existing
CiukiOS `w32_dib_encode` for the spare-bit masks `{0x7fc0,0x0038,0x0007}`.
Keep such layouts on the established fallback, while retaining the RGB565 row
loop. The test must check actual mask pixels, including spare-bit variants.

[Microsoft Animation Control Styles](https://learn.microsoft.com/en-us/windows/win32/controls/animation-control-styles)
specifies first-frame colour transparency and the pre-v6 worker thread. The
pinned Wine Animate source retains its control critical section. A successful
mask draw establishes bitmap contents, but cannot validate a decoded snapshot
rejected for its format, device, buffer length or allocation failure. Track
snapshot validity independently and test A, B-fallback, A with real GDI.

Multi-object observations are overlapping dependencies/alternatives. Capture
one wall/blocked endpoint at wake, charge every dependency before any log
output, then emit the bounded slow-wait records. A logger that advances ticks
and blocked counters must leave every charged duration unchanged. No object
owner is inferred from a generic WORD value.

The Resource Kit chapter 28 (`wrkc28_8.htm`, read-only lead checkout) confirms
32-bit CPU-intensive GDI and mixed USER components; it supplies no basis for
changing locks in this corrective round. Startup/page completion remains
deferred by the Round 2 amendment.

The [official ReactOS source browser](https://doxygen.reactos.org/df/d12/dll_2win32_2comctl32_2animate_8c_source.html)
confirms the same mask/AND/OR sequence and releases the control critical
section before joining the animation worker. This comparison supports
retaining stream synchronization; it does not identify boot 176 wait objects.
