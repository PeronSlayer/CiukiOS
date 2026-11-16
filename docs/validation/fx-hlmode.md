# Half-Life Win32 mode transitions and menu resources

This record covers the Win32 lane of `docs/directives/fx-hlmode.md`, after
the lead's scope amendment. Savage programming, accelerator initialization
and the kernel's mode-prepare bound belong to `fx-savageddx`.

## Research and decisions

- Microsoft [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
  distinguishes unsupported modes from driver failure. A supported mode must
  not become a driver failure merely because the personality stopped waiting
  for a still-running transaction. Keep the lease transaction pending until
  its actual reply; retry explicit transient refusals only after consuming
  that reply. Never replay an in-flight mode change.
- Microsoft [IDirectDraw7::SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode)
  requires the window's owning thread and invalidates primary surfaces when
  the mode changes. USER's common lease path serves both CDS and DirectDraw;
  stale presentation tuples must not survive a failed replacement.
- Microsoft [LoadStringA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-loadstringa),
  [FindResourceExW](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-findresourceexw)
  and [LoadLibraryExA](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibraryexa)
  specify module string blocks and resource-only loads. The existing loader
  already tries Italian, primary Italian, neutral, US English, English and
  any language. A literal IDS_MAIN name is not proof of a failed lookup:
  compare the original resource contents before changing selection policy.
- Wine 10.0 [NTDLL resource lookup](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/resource.c)
  and [USER string loading](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/resource.c)
  provide the primary implementation comparison for language fallback,
  tagged datafile handles and length-prefixed string blocks. The existing
  CiukiOS policy matches the relevant Italian/neutral/English cases.
- Microsoft [CreateDialogParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createdialogparama)
  initializes controls through WM_INITDIALOG. A template caption, a window's
  stored text and pixels drawn by an application are different evidence.
- Microsoft [RegQueryValueExA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regqueryvalueexa)
  specifies access rights, missing-value errors and caller buffer sizes.
  Cache whole broker replies below the existing ANSI/Unicode facade so those
  API semantics remain intact.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc31_1.htm` in the
  lead checkout, describes registry caching and dynamic in-memory keys.
  A cache must not hide another process's writes or account revocation;
  an arbitrary time-to-live is not a coherence mechanism.

The registry read cache uses a kernel-owned invalidation stamp, queried
against the client's live REGISTRY endpoint without a broker RPC. Only the
SYSTEM REGISTRY and ACCOUNT roles can bracket publication. A writer makes
the stamp uncacheable before changing data and advances it after publication;
service stop/restart also invalidates it. ACCOUNT brackets the publication of
its committed database, including enable/disable and profile changes. A
missing publisher, outstanding writer, dead endpoint or failed stamp query
bypasses the cache. Read replies are admitted only if the stamp is unchanged
across their RPC. Mutations and actual broker-handle closes invalidate local entries as
well. Cache entries are bounded; no account authorization is cached at the
broker and its existing before/after checks remain in place.

Eight retained broker handles and 64 distinct local HKEYs cover repeated
read-only open/query/close cycles; closed aliases are immediately invalid.
Thirty-two whole value replies of at most 4096 data bytes are cached. Dynamic
HKDD and its descendants, unknown handles, larger values and failed coherence
queries use the broker. Handle access masks are part of the open-cache key.
Native writes and Win32 create/set/delete operations bracket publication;
ordinary persistence of already-published lazy hives does not change values.
ACCOUNT publishes its committed database behind the same barrier. Its
publication wrapper fails closed if either barrier cannot complete.

## Evidence boundaries

The supplied excerpt loads `sw.dll`, including software-renderer exports,
and grants 640x480x16. It does not contain per-second `[lease]` records.
Its last records still show live Half-Life threads; there is no exception,
fault or Half-Life exit record. A post-error crash diagnosis needs the later
capture. The icon fixtures named `hl.exe` in the lead checkout are synthetic
3 KiB files, not the original game.

The read-only original CD archive was subsequently inspected locally, using
the file descriptor and compressed-block format documented by upstream
[unshield](https://github.com/twogood/unshield/blob/master/lib/file.c) and
[its cabinet definitions](https://github.com/twogood/unshield/blob/master/lib/cabfile.h).
Only the necessary files were extracted to disposable scratch space. Its
`hl.exe` has PE timestamp `36580dc5` and image size `00127000`, matching the
log. RT_DIALOG 144 and 221 literally contain the IDS_MAIN captions. The
matching `hl_res.dll` has US-English language entries and real text in string
blocks 12, 17, 18 and 27, with sizes 1422, 528, 506 and 1040 bytes: the exact
sizes reported by successful T23 lookups. No commercial resource payload is
added to the repository or quoted here.

RT_DIALOG 174 has an empty caption and exactly two owner-drawn buttons
(IDs 1 and 2), with no STATIC body control. This matches the empty
CreateDialog diagnostic shape: that diagnostic records the caption and
visible STATIC text, not the application's custom drawing. The excerpt
alone does not demonstrate an empty rendered dialog or a failing resource
API. The authored host fixture exercises actual USER LoadStringA/W through
KERNEL32, NTDLL and the PE walker, with Italian, primary Italian, neutral and
English resources, tagged datafile handles, missing entries and short buffers.
The same production fixture also returned nonempty text for all eleven
menu-help IDs 188–198 in the original resource DLL using Italian-to-English
datafile fallback. Only a count was recorded; no resource text was emitted.
No speculative localization substitution is made.

USER's ordinary desktop RPC timeout is two seconds. The excerpt's driver
initialization takes substantially longer, and the kernel prepare wait can
itself take five seconds. Abandoning a lease RPC at two seconds lets the game
tear down or reissue a request while the first operation is still running.
The personality must consume the definitive result and keep pumping events
while releasing USER's lock between waits.

Activation can itself revoke a previous full-screen owner, so its request
also waits for the definitive answer. Answered ETIMEDOUT, EAGAIN and EINTR
lease refusals retry with yielding backoff; EBUSY retries only for release
or the foreground requester. A terminal desktop restore returns EIO rather
than an endlessly retryable EBUSY. Real I/O failure, lost ownership, bad
parameters and unsupported modes retain their error semantics. A window
retired while the wait releases USER is revalidated before updating its
lease record. DirectDraw reconciles the previous primary's lost state before
returning a failed replacement, so later Lock cannot expose a stale tuple.

The delegated display boundary preserves ETIMEDOUT/EAGAIN/EINTR/EBUSY from
BIOS preparation and framebuffer admission before any scanout programming.
Those errors were previously flattened to EIO, preventing USER from choosing
the retry path. Firmware programming, decode and commit errors keep EIO.
The presenter excludes transient refusals from its hardware recovery budget;
the desktop continues timed retries for these refusals beyond three attempts.
No prepare bound, accelerator sequence or driver code changes.

## Renderer and performance limits

The game selects its software renderer (`sw.dll`); no OpenGL renderer is
loaded on this path and the startup record lists no compatibility shims.
The 640x480x16 RGB565 DirectDraw path normally has pitch 1280, so
`ddraw/native.c:frame` submits its existing buffer directly. Its extra
allocation/conversion branch is for differing pitches or explicit RGB555;
there is no evidence that either branch explains this recording. No renderer
preference, timer granularity or pixel format is changed without evidence.
Sleep uses the kernel's timed wait, while DirectDraw paces presentation at
its existing 60 Hz slot; changing those policies would not remove the
software renderer's measured user CPU.

The supplied log has 44 main-thread activity samples naming REGISTRY:
51,132 sampled milliseconds, of which 45,814 are blocked (these are disjoint
samples, not one continuous interval). The host workload now needs one
broker RPC for 1000 same-handle value reads and two RPCs for 1000 repeated
open/query/close cycles. These are call-count measurements, not T23 frame
rate or CPU improvements. A per-256-query registry-cache hit record permits
the lead to verify the actual application's hot path. The existing lease
telemetry must be collected on the next integrated image before assigning
the remaining copy, conversion and presentation costs.

Host verification and the lead's remaining T23 checks are recorded in
`build/codex/fx-hlmode-report.md`.
