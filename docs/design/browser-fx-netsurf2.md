# NetSurf remaining browser integration

Directive: [fx-netsurf2](../directives/fx-netsurf2.md). Research checked against
the pinned NetSurf 3.11 release source before implementation.

* [NetSurf release sources](https://www.netsurf-browser.org/downloads/source/)
  and its [frontend window interface](https://raw.githubusercontent.com/netsurf-browser/netsurf/master/include/netsurf/window.h):
  Ciuki's frontend owns one native window per process. Reuse DESK_LAUNCH and
  transfer navigation data through a bounded, single-use profile record; never
  turn a POST into a GET or navigate the opener on failure. Intercept `_blank`
  before core navigation and implement Duktape's Window.open binding. User
  activation lasts only for the synchronous native click dispatch. Scripted
  events, load handlers and timers cannot create activation. Keep one blocked
  request, with a visible Allow action; opening it consumes that request.
* Profile writes keep the existing dead-owner-safe transaction lock and atomic
  replacement. Reload bookmarks under that lock before editing; history merges
  pending visits into the latest disk state. Publish an atomic change token
  after a successful replacement, polled by other windows to reload their
  stores and refresh an open History/Bookmarks page. Never save a stale hotlist
  on exit. Retain history-clear generation and retention policy.
* [RFC 9110 CONNECT, section 9.3.6](https://www.rfc-editor.org/rfc/rfc9110.html#section-9.3.6):
  retain authority-form CONNECT and start the existing hostname-verifying TLS
  engine only after a successful response. Proxy credentials belong on the
  proxy hop and must not enter the encrypted origin request. Keep transport
  and document admission limits unchanged.
* [RFC 9110 proxy authentication, section 11.7](https://www.rfc-editor.org/rfc/rfc9110.html#section-11.7):
  distinguish 407 from origin authentication, prompt for replacement Basic
  credentials, and require explicit retry rather than replaying a POST.
  Credentials are profile data, excluded from diagnostic records and launch
  arguments. Unsupported authentication schemes remain an explicit error.
* [RFC 7578](https://www.rfc-editor.org/rfc/rfc7578.html): multipart submissions
  retain ordered/repeated fields and selected binary files. Serialize a random
  delimiter, quoted disposition parameters and explicit body length within the
  existing 64 KiB POST limit. Reject delimiter collisions and over-limit input.
* NetSurf 3.11 `desktop/print.c`, `content/hlcache.c:hlcache_handle_clone` and
  `html.c:html_clone` show that upstream's generic print path cannot clone
  HTML. Use a separate scripting-disabled print document and the existing
  raster/PS/PCL spool bridge. Select CSS_MEDIA_PRINT before stylesheet loading
  and box construction, including print stylesheets. Retain paper dimensions,
  inclusive ranges and spooler-owned copies. Never call the asserting clone
  implementation or mutate the on-screen layout.

The owner's Resource Kit was read in place: chapter 20, `wrkc20_3.htm`,
“Browse in a New Process”; chapter 11, `wrkc11_1.htm`, spooling. Native window
processes share profile data; the existing G31 worker publishes complete raw
jobs and handles copies. No private text or media is redistributed here.

## Implemented boundaries and verification

Patch 0024 implements core `_blank` interception, synchronous mouse activation,
the Duktape `Window.open` binding and print-media selection. `navigation.c`
owns bounded private records (`Window-XXXXXX`, requested mode 0600, 128 KiB maximum)
and rejects malformed tokens, non-regular records and replay. POSIX hosts also
require current-UID ownership and no group/other permission bits. CiukiOS uses
the kernel's authenticated profile-prefix/owner policy: `px_stat_fill` in
`src/kernel/proc/posixpath.c` reports synthetic mode 0666/uid 0 for FAT files,
so testing those bits would reject every native handoff. This matches
[Microsoft's filesystem comparison](https://learn.microsoft.com/en-us/windows/win32/fileio/filesystem-functionality-comparison#security)
and the existing [user security contract](user-security-contract.md): FAT32
has no Unix owner/ACL metadata; CiukiOS authorizes profile access in the kernel.
No kernel policy or ABI is changed. Native
launch arguments contain only `about:ciuki-window/<token>`; the recipient
unlinks the record before navigation and retains URL, referrer and POST data.
The original window remains on its document. Launch failure removes staging.
Window.open returns null: a native process window has no in-process WindowProxy;
named-window reuse and cross-window scripting are outside this directive.
(Superseded by fx-bc-nw5: named targets reach other window processes through
a profile window registry and `window.open` returns a cross-process proxy;
see [fx-bc-nw5](../validation/fx-bc-nw5.md).)

Bookmark transactions reload the latest hotlist before adding an entry;
upstream automatic hotlist saves remain disabled by a null save path. History
reload merges local pending visits and honors the existing clear generation.
Successful replacements publish a unique change token. A one-second callback
on NetSurf's existing scheduler wakes idle windows, reloads the stores and
refreshes an open History/Bookmarks page. Choices writes also take the profile
lock. A failed notification or reload is surfaced or retried, not rolled back
over another committed edit.

Internet Options retains shared non-secret policy but now reads/writes proxy
credentials in the committed user's `Application Data/NetSurf/Proxy.cfg`.
Legacy global credentials are ignored; users re-enter them in their profile.
Saving global policy removes its credential values. Without a committed user
profile, the applet refuses to save nonempty credentials globally. Browser
prompts use the selected browser profile, validate the credentials, mask the
password and require an explicit retry so that POST is never replayed silently.
The pool keys tunnels by origin port as well as origin host, proxy endpoint
and credentials. CONNECT headers and proxy credentials never enter the TLS
origin request or diagnostics.

Printing serializes the live DOM, without scripts, to a separate bounded HTML
document using the original base URL. CSS_MEDIA_PRINT is set before stylesheet
loading/selection and box construction; `<style media=print>`, linked print
stylesheets and `@media print` use the same libcss machinery as screen content.
The snapshot is laid out to the printable width at 96 CSS pixels per inch.
NetSurf's print redraw flags move fitting text/cells/objects past page boundaries;
skipped pages are still traversed to calculate an inclusive range correctly.
Only the snapshot receives PRINTED box flags. All exit paths restore print
globals, the framebuffer surface and image accounting. G31 owns copies and
publication of the complete PS/PCL job. This retains NetSurf 3.11's CSS and
layout capabilities; it does not add unsupported CSS paged-media features.

`test_netsurf2` runs the real browser, form encoding, Duktape and print renderer,
plus a separately implemented Python/OpenSSL CONNECT peer. The proxy fixture
uses an inherited Unix stream because the implementer's sandbox forbids TCP
sockets, getsockopt and send/recv syscalls; only endpoint creation/status and
stream I/O are substituted, with CONNECT parsing and verified BearSSL TLS
unchanged. Existing kernel/lwIP transport fixtures remain separate evidence.
The long print fixture distinguishes screen and print CSS and verifies three
complete pages at the host PS sink. G26C still covers inclusive range, paper,
orientation, margins and error cleanup, with G31 covering spooler copies.
The concurrent profile fixture merges edits from two independently stale
processes, tests change notification/reload, clear/retention and dead-owner
recovery. Exact commands, results and sandbox limits are in the implementer's
`build/codex/fx-netsurf2-report.md`; no image or hardware evidence is claimed.
