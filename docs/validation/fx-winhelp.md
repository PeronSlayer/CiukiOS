# fx-winhelp: complete-source viewer port and host evidence

Checked on 2026-11-15 against `docs/directives/fx-winhelp.md`, including the
lead decisions at 04:15 and the round 3 note at 06:15. They authorize missing
commands, hosted NetSurf, production staging and whole-viewer acceptance;
no scope decision remains pending.
This record describes source and host evidence, not an accepted OS image.

## Implementation

Round 3 staging decision (2026-11-15): keep the native Start > Help system
topics, and hand foreign files from that window to the installed Wine viewers.
Register `.hlp` with `WINHLP32.EXE` and `.chm` with `HH.EXE` in the broker's
versioned component defaults, preserving user changes on subsequent boots.
The normal upper build produces all seven help PEs; image assembly verifies
their recorded bytes, imports and fixed-base spans before extending the
builtin store. Replace only the known HHCTRL forwarder and URLMON absent-DLL
stub. URLMON's WININET imports require the complete dependency: using only
the qualified upper store exposed missing `CommitUrlCacheEntryW` (WININET
was absent there). The Help recipe builds the original WININET module with
the existing CRT/TLS adaptation; it does not change its upper qualification
flag. SHCORE comes from the existing qualified upper build. The
[pinned SHLWAPI export specification](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/shlwapi/shlwapi.spec)
confirms its SHCORE forwarders. Runtime qualification stays separate from
static deployment evidence, as required for the existing WSH staging path.
This follows [Microsoft WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa),
the pinned [Wine HHCTRL source](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/hhctrl.ocx/hhctrl.c)
and its `programs/hh/main.c` launcher (LoadLibrary/real doWinMain), checked
against this tree's USER resolver and image/store pipeline. The read-only
Resource Kit `wrkapph_5.htm`, lines 337–375, confirms system Help's
Contents/Index/Search browser navigation. Authored runtime fixtures follow
the [helpdeco format notes](https://raw.githubusercontent.com/pmachapman/helpdeco/master/helpfile.txt)
and the already cited upstream CHM reader structures. Host acceptance must
execute the complete PEs; an H0 bind or parser seam alone does not qualify UI.

Patch 0038 omits the collector's diagnostic thread name:
[Microsoft SetThreadDescription](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreaddescription)
requires Windows 10 1607, and [Wine's collector](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/wininet/http.c)
does not use its return value. There is no eager W21 import after that
adaptation. WININET's existing delayed Schannel/certificate/DHCP/IP-helper
failure imports remain recorded, and patch 0016 still rejects unavailable
TLS. CHM resources use ITSS and NetSurf; no networking qualification follows
from deploying this dependency.

The build also produces a standalone `whole-viewer.exe` and original
`authored.hlp`/`authored.chm` under `/System/Win32/Fixtures/Help`, with an
input/output hash manifest. The PE requires real WinHelp RichEdit text,
CreateButton/DisableButton effects, contents/keyword lookup, positioning,
HLP and HTML popups, populated CHM contents/binary index, ALink/See Also,
search results, A/W window types, NetSurf-painted CSS pixels and teardown.
Tests never replace the viewer entry points with host success callbacks.
The confined H1 preflight remains required before any host PE execution.

The SHA-256-pinned Wine 10.0 archive supplies the complete WINHLP32, HHCTRL,
ITSS, HH, URLMON, PROPSYS and WININET modules. The isolated recipe retains every upstream C,
header and lexer unit and compiles them all. The original HLP reader,
macro lexer/table, RichEdit layout, CHM storage, TOC, sitemap index and search
remain in their viewers. Patches and canonical private glue are identified
individually in `third_party/wine/PATCHES.md` and the build manifest.

USER routes WinHelpA/W through bounded, copied WM_COPYDATA arguments to an
installed Wine viewer; it launches that viewer when needed. Structured
Unicode arguments are converted before crossing the process boundary.
Control maps are resolved in the caller. The receiver implements macros,
context/contents/finder/keyword/multikey, popup positioning, actual popup
windows, 1024-unit HELP_SETWINPOS placement and per-caller HELP_QUIT.
Macro syntax failures return failure. The original parser remains responsible
for macro syntax and the document. Unsupported legacy placement commands
now fail instead of reporting success after ignoring their arguments.

USER's HtmlHelp compatibility exports call real installed HHCTRL exports
when available. CiukiOS additions cover literal/resource/CHM text popups,
control-to-popup maps, keyword and associative lookup, binary index entries
and See Also references, selected index entries, search-query population,
window-type results and ANSI/Unicode conversion. HH_DISPLAY_SEARCH selects
the Search tab and populates its query; Microsoft says it does not execute
the search. The original search UI/engine remains responsible for searching.

## Embedded HTML decision

Use a hosted child view. The existing NetSurf port is a native ELF program
with its own libc, so linking it into a PE DLL would mix runtime boundaries.
Wine owns an actual WS_CHILD HWND, painting, input, resizing, navigation and
teardown. The native NetSurf child uses the existing desktop surface protocol
with a private parent channel, without creating a separate desktop window.
No public kernel ABI or public SDK header changes are needed.

A second private channel requests `its:`, `ms-its:` and
`mk:@MSITStore:` resources from the parent. Wine ITSS opens the original CHM
streams; if private deployment precedes global COM registration, HHCTRL loads
the real ITSS class factory and retains its module with the document. The
[Microsoft IClassFactory contract](https://learn.microsoft.com/en-us/windows/win32/api/unknwn/nf-unknwn-iclassfactory-createinstance)
and pinned Wine factory were checked before adding this activation glue;
 complete Wine URLMON provides MIME detection. Read-only shared
surfaces carry the body to NetSurf's real HTML/CSS/image handlers. Relative
URLs resolve within the archive namespace, including root-relative and
nested CSS resources. Location updates return to the parent for HH_SYNC. Its archive-prefix
comparison and absent-topic URL suffix are corrected, with URL construction
bounded to the existing INTERNET_MAX_URL_LENGTH buffer.
Back/forward/reload/stop use NetSurf's actual history/navigation APIs.
Damage/cursor acknowledgements use a bounded queue matching the existing
64-message channel queue, and cursor requests map to system cursors. The
child's G5 clipboard requests translate to the real USER clipboard, with
movable global-memory ownership and retained transfer descriptors. Eager
Unicode text is supported; asynchronous watching is explicitly declined so
the toolkit queries the real sequence. Print actions use NetSurf's existing
formatted-document printer and modal controller inside the hosted view.
These parent HWND and modal paths still require lead runtime evidence.
The fixed fetcher registration table gains three slots for the three CHM
schemes; fetch concurrency, document/cache and hardware memory limits do not
change. CHM body transfers retain the existing 8 MiB browser document bound.

The host build copies current ABI/sysroot headers into its disposable adapter
include directory because the supplied shared SDK predates this worktree.
The shared SDK is read-only and unchanged. Normal native builds still use
their own SDK's headers.

## Research and resulting choices

- [Microsoft WinHelpA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-winhelpa)
  defines pointer-bearing commands, control maps, macro execution and popup
  behavior. Copy arguments across WM_COPYDATA; do not send process pointers.
- [Microsoft HELPWININFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-helpwininfoa)
  specifies 1024 display units. Scale through 64-bit arithmetic to the
  actual screen instead of treating coordinates as native pixels.
- [Microsoft HH_DISPLAY_TEXT_POPUP](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-display-text-popup-command)
  covers literal text, resources and CHM text topics. Return the actual popup
  HWND, with owned text, font, colors and margins.
- [HH_TP_HELP_WM_HELP](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-tp-help-wm-help-command)
  and [HH_TP_HELP_CONTEXTMENU](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-tp-help-contextmenu-command)
  map control IDs to text topics. Both display the popup directly and use
  `/cshelp.txt` by default; CONTEXTMENU does not create a What's This menu.
- [HH_SET_WIN_TYPE](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-set-win-type-command)
  and [HH_GET_WIN_TYPE](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-get-win-type-command)
  govern retained window definitions. GET takes an address of a pointer,
  whereas Wine 10.0 copied a whole structure to that address. Correct A/W
  results and retain strings with the definition.
- [HH_GET_WIN_HANDLE](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-get-win-handle-command)
  takes the window-type name in dwData;
  [HH_INITIALIZE](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-initialize-command)
  writes a DWORD cookie, independent of pointer size.
- [HH_DISPLAY_SEARCH](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/hh-display-search-command)
  selects/populates Search without executing it. This supersedes the round 1
  assumption that the command itself must execute a search.
- [Wine WinHelp](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/programs/winhlp32/winhelp.c),
  [Wine HHCTRL](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/hhctrl.ocx/hhctrl.c)
  and their pinned local sources expose missing API commands. Add glue around
  the original engines and keep their implementation units.
- [Wine's HLP reader](https://github.com/wine-mirror/wine/blob/wine-10.0/programs/winhlp32/hlpfile.c)
  and [helpdeco's format notes](https://raw.githubusercontent.com/pmachapman/helpdeco/master/helpfile.txt)
  guide the authored HLP fixture. The directory root needs a separator for
  its second leaf. Running the real Wine reader revealed a full-block copy
  beyond a partial final topic block, signed byte-decoder/hash overflow and
  unaligned integer loads. Bound the copy and use the existing byte readers
  and unsigned wrap arithmetic, preserving format semantics.
- [Free Pascal's CHM reader](https://gitlab.com/freepascal.org/fpc/source/-/raw/main/packages/chm/src/chmreader.pas)
  and [CHM structures](https://gitlab.com/freepascal.org/fpc/source/-/raw/main/packages/chm/src/chmtypes.pas)
  document binary keyword leaves, See Also and topic/URL indirections. Read
  this missing layer through Wine ITSS, validating records and links, then
  use Wine's original index and topic chooser.
- [Wine RTL conversion](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/rtlstr.c)
  supplies the IPv6 text conversion imports needed by URLMON. Preserve its
  parser/formatter while adapting private types, numeric and core memory
  primitives; test compressed zero runs, IPv4 tails, scope, port and buffers.
- [Wine MIME implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/urlmon/mimefilter.c)
  and [Microsoft MIME detection](https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/platform-apis/ms775147(v=vs.85))
  support using real URLMON rather than a successful no-op MIME shim.
  Its eight ordinal forwards require the complete PROPSYS module; the pinned
  [Wine property-variant source](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/propsys/propvar.c)
  was checked before adding that dependency. Existing upstream unsupported
  exports are retained and are not treated as proven functionality.
- [Microsoft clipboard publication](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setclipboarddata),
  [retrieval](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getclipboarddata)
  and [enumeration](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumclipboardformats)
  govern the hosted view's clipboard bridge: open before enumeration/get,
  copy and unlock borrowed data, and transfer GMEM_MOVEABLE ownership only
  when publication succeeds. The original USER implementation supplies the
  shared clipboard; the hosted process does not create a separate clipboard.
- [NetSurf developer documentation](https://www.netsurf-browser.org/developers/)
  and the pinned framebuffer frontend support the native hosted-view choice.
  The owner's read-only Resource Kit `wrkapph_5.htm`, lines 337–375, describes
  browser formatting and distinct Contents/Index/Search navigation. No media
  text is copied into this worktree.

## Verification boundary

`build/codex/fx-winhelp-report.md` records exact commands, results and hashes.
The source/artifact tests reconstruct patches from the verified archive and
check every implementation input/object, PE layout, exports and CRT imports.
Runtime host tests execute the production USER routing, Wine macro lexer and
receiver, Wine HLP reader, binary index parser and actual NetSurf engine with
CHM/LZX resources. Native Help regressions separately cover contents, index,
search, layout, popups and navigation. They are not evidence that Wine's
entire UI has run on CiukiOS.

Keep sanitizer leak detection unchanged. A subprocess that prints functional
PASS and then fails at LeakSanitizer shutdown is a failed test. The sandbox
ptrace restriction prevents clean leak evidence. Production store assembly,
exact hashes/imports, binary manifest, Windows aliases, file associations and
real H0 loader binding are host tested. H0 observes DllMain without running
PE instructions. Whole-viewer execution stops at the demonstrated i386
confinement preflight before mapping any PE. Guest COM activation, real HWND
surface/input integration and whole Wine UI acceptance therefore remain
unqualified. No QEMU, image build or hardware run is performed by this
worktree; static staging never sets `runtime_qualified` to true.

## fx-hostred2c: the context popup and the activation transfer (2026-12-24)

`win32.wine.test_help_deployment` `test_whole_viewers_on_confined_runtime`
failed `HLP has an actual visible popup` (`tests/host/win32/wine/whole_viewer.c:76`).
The suspects were cross-process `FindWindowExA`, `GetWindowLongA(GWL_STYLE)` and
`GetDlgItem`. A diagnostic copy of the fixture listed the top-level windows
right after `WinHelpA(HELP_CONTEXTPOPUP)` returned TRUE. Only the main
`MS_WINHELP` window and the viewer's own window were left, and the main window's
style and its 0x701 child were read correctly across processes. So the popup
had been destroyed before `WinHelpA` returned. The winhlp32 child's log shows
the same order: CREATE, show, ACTIVATE, then CLOSE of the popup.

Cause: the window manager answers the popup's activation request with two
`DESK_V3_ACTIVATE` events before its RESULT. The first has focused 0 for the
main window, with the same-application-thread word. The second has focused 1
for the popup (`desk_focus` in the window manager's `input.c`; the H1 adapter's
`activate`). USER handled them one at a time, so the main window got
`WM_ACTIVATE(WA_INACTIVE)` with lParam 0 (`sdk/win32/user32/input.c`
`activate_thread`, the `changed && old` pair). Wine's
`programs/winhlp32/winhelp.c` `WINHELP_CheckPopup` treats a `WA_INACTIVE` whose
lParam is not the main window, the popup or a window the main window owns as
another application taking the activation. It then calls
`WINHELP_ReleaseWindow(popup)`.

Sources: Microsoft Learn,
[WM_ACTIVATE](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-activate)
("If the low-order word of wParam is WA_INACTIVE, lParam is the handle to the
window being activated"). Wine 10.0 `dlls/win32u/input.c` `set_active_window`
sends `WM_NCACTIVATE`/`WM_ACTIVATE` to the previous window naming the new one,
then to the new window naming the previous one, and then calls
`set_focus_window`.

Decision: the thread's own activation request (`u32_set_active`, behind
`ShowWindow`, `SetWindowPos` and `SetActiveWindow`; and `SetForegroundWindow` of
its own window) is one activation. While the request waits, a same-thread
deactivation of the active window is held. The activation that follows then
moves the activation from that window in Windows order. The hold ends with the
deactivation as it came in four cases: another deactivation, an activation that
does not take place, a nested request, or the end of the request. The window
manager's own activations (a click, Alt+Tab, another application) are
unchanged. Host-model regression: `tests/host/win32/user32/helppopup_test.inc`.
It fails on the unchanged `input.c` and the deployment test fails on the
unchanged core store; `build/codex/hostred2c-report.md` has the commands.

## fx-hostred2c round 2: activations the window manager starts inside the thread (2026-12-24)

Review rv-hostred2c found the same defect class on a path round 1 left out
(its decision D1). An activation the window manager starts itself between two
top-level windows of one thread (Alt+Tab, or the activation that follows a click)
still deactivated the old window with lParam 0, so the WM_ACTIVATE path of
`WINHELP_CheckPopup` released the popup on such a change (for example Alt+Tab
between the WinHelp windows). A button-down outside the popup still releases it
through `WM_LBUTTONDOWN`/`WM_NCLBUTTONDOWN` (`programs/winhlp32/winhelp.c:974-985`),
as winhlp32 does on Windows; that path is unchanged (review rv-hostred2c-r2 Nit 1).
This section replaces round 1's sentence "The window manager's own activations ...
are unchanged" for changes that stay inside the thread.

Sources (Wine 10.0, `build/external/wine-10.0`):

- `dlls/win32u/input.c:2113` `set_foreground_window`. When the new window
  belongs to the calling thread, it calls `set_active_window(hwnd, NULL, mouse,
  TRUE, 0)` (`:2145-2146`), whoever started the change. Only a change between
  threads passes 0. The old window's thread gets
  `WM_WINE_SETACTIVEWINDOW(0)` (`:2136-2138`), which
  `dlls/win32u/message.c:2100-2106` turns into `set_active_window(0)`. When the
  old window is this thread's and the new one another thread's, the call is
  `set_active_window(0)` (`:2139-2140`).
- `dlls/win32u/input.c:1915` `set_active_window`. The WH_CBT hook gets
  `hWndActive = previous` (`:1929-1931`). The previous window's
  `WM_NCACTIVATE(FALSE)` and `WM_ACTIVATE(WA_INACTIVE)` name the new window
  (`:1933-1938`), and the new window's pair names the previous one
  (`:1993-1997`). The focus moves only if the window is still active
  (`:2002-2014`).
- The window manager's deactivation names the new window's Win32 thread in its
  third word (`apps/desktop/input.c:551-558` in `desk_focus`, the 12-byte form
  for a Win32 client). One `desk_focus` call queues the focus-0 event, the
  held-modifier keys (`:586-590`) and the focus-1 event (`:592-597`) in that
  order, on the one send queue the process's windows share
  (`apps/desktop/client.c:1645-1662`).

Decision (`sdk/win32/user32/input.c`, `desktop.c`, `internal.h`):

- `u32_activate_thread` also holds a focused-0 event when no request is
  pending, if all of these hold (`transfer_holds`):
  - the event's thread word is non-zero and names this thread;
  - its second word says the activation stays in the application thread;
  - the window is this thread's active top-level window;
  - nothing is held yet.
- The 8-byte form and a zero thread id are delivered at once, as before. This
  covers the H1 adapter and a system-modal overlay of another program.
- The hold has a bound. `pump()` calls `u32_activate_drained` after
  `lease_input_drain(u32_drain_channel(t))`. When no request of the thread is
  waiting, it delivers a held deactivation as it came. A pair split across two
  reads, or across the drain's 256-packet limit, still gets lParam 0. A
  deactivation is never lost and never waits past the pump that read it.
- Round 1's settle points stay:
  - another deactivation;
  - an activation that does not take place (a hidden window, a WH_CBT
    refusal);
  - the thread's own request (`transfer_begin`);
  - the end of the request (`transfer_end`).
- `transfer_end` saves the last error before it delivers a held deactivation
  and restores it afterwards (review finding 3). `u32_set_active` and
  `SetForegroundWindow` therefore still read the request's own error 5.
- `tests/host/win32/user32/test_user32.py` `LATER_ENTRIES` gives an earlier
  `input.c` an empty `u32_activate_drained` for the old-revision comparison
  builds.

A held window stays active until the activation that follows it. A WH_CBT hook
then sees it as `hWndActive`, as in Wine (`:1929-1931`); before, the hook saw 0.

`activate_thread`'s deferral of a hidden window's activation (`focus_pending`)
cannot be reached from a window manager event. The hidden-window return just
before it ends such an activation first. Case d1 covers that return.

Host-model regression: `tests/host/win32/user32/helppopup_test.inc` cases a-j
(review finding 4). Its names now start with `hpop_` (review finding 1). Each
case was run alone (`CIUKI_HELPPOPUP_CASES`) on the fixed tree, on HEAD's
`input.c`, on HEAD's `desktop.c`, on round 1's base `input.c` (`0b3181154`),
and on nine single-edit mutants of the new `input.c`. Every case passes on
the fixed tree and fails under at least one variant. The failing line
numbers are in `build/codex/hostred2c-report.md`, section "Round 2".
