# fx-winhelp: complete-source viewer port and host evidence

Checked on 2026-11-15 against `docs/directives/fx-winhelp.md`, including the
lead decisions at 04:15. Those decisions authorize missing-command additions
and the hosted NetSurf integration; no scope decision remains pending.
This record describes source and host evidence, not an accepted OS image.

## Implementation

The SHA-256-pinned Wine 10.0 archive supplies the complete WINHLP32, HHCTRL,
ITSS, HH, URLMON and PROPSYS modules. The isolated recipe retains every upstream C,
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
ptrace restriction prevents clean leak evidence. Guest PE load/COM activation,
real HWND surface/input integration, full Wine contents/index/search and popup
acceptance, and production builtin/image staging remain unqualified. No QEMU,
image build, hardware run or promotion is performed by this worktree.
