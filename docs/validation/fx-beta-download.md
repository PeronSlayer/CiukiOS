# fx-beta-download host validation

Directive: [fx-beta-download](../directives/fx-beta-download.md). Policy and
sources: [browser-fx-beta-download](../design/browser-fx-beta-download.md)
(RFC 9110 §8.6, RFC 9112 §§6.3/7.1, RFC 6266 §§4.2–4.3, pinned NetSurf 3.11
`content/hlcache.c`, `content/llcache.c`, `desktop/download.c`).

## Browser HTTPS download harness: missing host clock seam (2026-11-03)

The first host run of `BrowserDownloads.test_real_https_callbacks_and_dialogs`
outside the implementer's sandbox timed out after 90 s in all eight modes.

Root cause: a test harness defect, not the streamed-download code.
`sdk/netsurf/port/tls.c` reads the host clock through the weak hook
`ciuki_host_clock_rtc`. It has no default, so the host build behaves as the
guest does without a qualified RTC (`uname().realtime_source != 1`).
`ciuki_net_start` then fails every `https:` job with `CIUKI_TLS_CLOCK` before
DNS or connect. The fetch log showed `stage=tls ... tls_code=2 rtc=0` and the
test profile reported `tls=clock url=about:query/fetcherror`. The error page
replaced the attachment, so no download callback ran. The harness's
`nsfb_event` hook waits for a terminal download state and had no exit for this
case, so the browser idled until the caller's timeout. Every other host
NetSurf harness defines the hook: `stack_fixture.c`, `tls_limits_test.c`,
`tls_entropy_test.c` and `proxy_fixture_client.c`.

Decisions:

* `download_browser_test.c` defines `ciuki_host_clock_rtc()` (true), as the
  other host harnesses do. Production TLS clock gating is unchanged.
* The harness fails fast and prints its state. It exits with status 3 when the
  test profile reports a shown document before any download existed, or when
  60 s pass without a terminal download state, which is inside the caller's
  unchanged 90 s limit. The pre-fix harness with this check fails in 0.27 s
  with `a document replaced the attachment before any download callback`,
  instead of hanging.
* The `denied` mode now saves into a real mode-0555 directory, so it exercises
  an `EACCES` refusal. Before, it used a nonexistent `/proc` path, which
  returned `ENOENT`. The Python test asserts the `errno=13` record (and
  `errno=17` for `duplicate`), the HTTPS `code=200` response and the download
  creation in every mode.

## Host evidence (this host, nice 19, ASan with `detect_leaks=1`)

| Command | Result |
| --- | --- |
| `python3 -m unittest tests.host.netsurf.test_download` | OK, 4 tests in 9.1 s; HTTPS modes small, large (32 MiB length), chunked (32 MiB), duplicate, denied, cancel-save, cancel and truncated all PASS |
| `python3 -m unittest tests.host.test_browser_download` | OK, 6 tests |

The peak RSS of the host browser process is 27,212 KiB for the 1 KiB download
and 27,592 KiB for both 32 MiB downloads, so the body streams to the store and
is not buffered.

## Review follow-up: fx-download2 (2026-11-04)

The native space mock now rejects drive indices >=26 and nonzero input
output-fields, matching `media_dev.c`. The committed ASCII-drive store fails
this regression at the first C: query; the corrected store passes C:/D:/E:,
A:/Z:, counting, reserve, query-error and ENOSPC cases.

Host HTTP wire replay below the production fetcher passes 32 MiB length and
chunked attachment promotion, explicit `BW_NAVIGATE_DOWNLOAD` retrieval,
and an initially queued retrieval without an allocated HTTP parser. Empty
length/chunked attachments each pass Save and Cancel. Independent SHA-256
readback and absence of staging are asserted. The largest observed streaming
realloc is 4 KiB. This seam bypasses network I/O and TLS; it is not HTTPS
integration evidence.

The production chrome callback test pumps input and redraw twenty times
while a worker is held in read, destination fsync, or staging fsync. Escape
cancels each task; partial destinations and staging disappear after I/O
returns. Process teardown cancellation/reaping also passes. Worker UBSan
tests cover progress after 1 KiB, thread-creation failure with ownership
retained, duplicate and fsync-ENOSPC retry, and independent content readback.
Storage UBSan tests retain the exact 8 MiB / 8 MiB+1 / 32 MiB length/chunked
hash proof, document limit, truncation and I/O failure controls. The five
socket-free acceptance/fixture/disk-oracle tests pass.

This sandbox denies loopback sockets (`EPERM`) and prevents LeakSanitizer's
ptrace operation. HTTPS fixture tests and ASan/UBSan runs with leak detection
enabled therefore fail for those environment restrictions; they are not
qualified by the offline results. The lead must rerun both unrestricted and
run the native `beta-download` acceptance suite plus T23 throughput, disk and
input/cancel checks for the integrated image. No QEMU, image build or hardware
run was performed in this follow-up.

## Small attachment creation replay: fx-dlcreate (2026-11-04)

The img17 evidence identifies source revision `e1def77ff6e9359f1e1c135dbf234e46e09c7e23`
and image SHA-256 `93a3ec4dc0a9a7488e1435a02f9d5ca0e02ee408fe2eac002ef99e4543d8d1b6`.
Its successful HTTPS transfer of 1,024 bytes does not establish download
creation. The fixture sends `text/plain` with a quoted attachment filename.
Patch 0025 already routes that disposition through download migration before
MIME sniffing, including in img17. The native store then sends ASCII `C` (67)
to `MEDIA_GET_SPACE`, whose kernel contract requires indices 0..25. The
resulting EINVAL returns from `ciuki_download_begin` before the frontend's
create record. The fx-download2 drive-index correction is already in img18.

The new automatically discovered host replay obtains the stimulus from
`acc-t23` and response bytes directly from `https_fixture.Handler.do_GET`.
It feeds those bytes through the production HTTP parser, fetcher, llcache,
hlcache, download context, frontend callback table and Save workers. Whole
response and bytewise delivery each pass with the POSIX store and with the
production native store compiled separately against a kernel-contract media
mock. It asserts normal navigation (no explicit Download flag), the parsed
filename/length, create/complete/saved records, the acceptance SHA-256 and no
staging leftovers. TLS/socket transport and the desktop compositor are seams;
this is not native HTTPS or reopen evidence.

Restoring only img17's ASCII drive mapping in a temporary native-store object
causes both native replays to fail with `drive=67 status=EINVAL`, no create
record and no frontend download. The POSIX replays and all nine other wire
replay modes still pass. No additional production fix is needed for img18.

The ten focused replay/callback/native-space/UBSan/runner-oracle tests pass.
The full thirteen-test run has two EPERM socket errors and two fatal
LeakSanitizer ptrace errors; leak detection remains enabled. Exact commands,
control reproduction, primary-source decisions and remaining validation are
in `build/codex/fx-dlcreate-report.md` in the investigation worktree. Protocol
sources remain [RFC 6266 §§4.2–4.3](https://www.rfc-editor.org/rfc/rfc6266.html#section-4.2),
[RFC 9110 §8.6](https://www.rfc-editor.org/rfc/rfc9110.html#section-8.6) and the
[pinned NetSurf 3.11 release](https://download.netsurf-browser.org/netsurf/releases/source-full/netsurf-all-3.11.tar.gz).
No source ABI/public SDK header, production code, image or diary was changed.

## Saved-file reopening: fx-dlreopen (2026-11-05)

The img23 evidence (image SHA-256
`d205d786c7dd7e61e2e549caf81a2500f433a81431c9c310e43c5c039fb7136f`)
passes the saved-file size/hash and staging-absence oracle. Serial line 911
records Save success; lines 971–980 record Files opening and a separate
legacy registry-service refusal. The failure screenshot shows Files' launch
error. The browser fixture lacked the production shell-open resolver and
launch-broker startup/polling; the native Files request therefore received
ENOSYS. The fixture now starts those existing services and refuses broker registration
failure or a missing resolver before launching the browser.

A second defect made the original exact-title oracle impossible for
CiukNote: its native v2 creation only emitted a focus record, whereas named
window diagnostics were restricted to v3. Native v2 creation/title changes
now use the same diagnostic, with the existing internal-window filter.
The acceptance cases and disk checks are unchanged.

The production desktop replay fails against the original fixture at worker
failure admission. With only the service fix, it fails both suites' original
reopen regexes: the real diagnostics contain `app=ciuknote` and no named
window record. With both fixes, the full shell-launcher host test passes,
including the original regex against native v2 creation and rejection of
wrong title/state. Files' real request transport passes separately. The
native-space, worker and stream/storage UBSan tests pass (3 tests), including
32 MiB length/chunked hashes, cancellation, retry and cleanup. Six download
runner/oracle tests pass; the seventh cannot create loopback sockets (EPERM).
The browser printing/Open/Open With host harness reaches its passing
assertions, then LeakSanitizer fails under the sandbox's ptrace restriction;
leak detection remains enabled. One early shell-launcher attempt also hit
the existing session-flush assertion; the final full run passes.

All nine download cases are identical between `beta-download` and `acc-t23`.
Only small requires reopening. The remaining cases retain their large/chunked
hashes, progress/Save cancellation, truncation, duplicate-name preservation,
permission retry and full-disk cleanup checks. Enabling the production
services changes fixture startup work, so all nine need native acceptance
reruns; these host tests do not establish broker startup, HTTPS, guest disk
latency or the final native application launch on an integrated image.
Research and the decision are recorded in
[browser-fx-beta-download](../design/browser-fx-beta-download.md#saved-file-reopening-fx-dlreopen).

### Broker registration review P2

The review found that a non-null resolver callback alone could admit a browser
fixture after endpoint registration failed. `desk_w32_start` now returns zero
only after a nonempty successful registration result, or `-EAGAIN` for a
transport failure, registration error or empty result. Browser setup propagates
failure before constructing its resolver worker or reporting a browser child;
the missing optional broker returns `-ENOSYS`. Failed initial registration also
leaves the broker owner and launch callbacks unpublished.

The added shell-launcher replay links the real `win32_native.c` broker and
injects failures only at its kernel record boundary. It covers denial,
transport failure and an empty result, then registration retry, resolver worker
failure/retry, and a native association dispatched through the production
mailbox consumer. Process creation and the editor's protocol messages remain
host seams; association resolution is supplied as a record after exercising
Files' real authorization and resolver queue. Both suites' unchanged exact
reopen regexes are checked against this real-broker replay's window diagnostic.
The pre-fix product fails with `desktop endpoint unavailable error=5` followed
by the assertion that browser setup must return `-EAGAIN`.

Final follow-up checks: the full shell-launcher test passes (80.760 s), as do
the native broker lifecycle/registry/supervision tests (2 tests), Files transport
(1 test) and download storage/worker/free-space UBSan checks (3 tests). The
download runner has 6 passing checks and one loopback-socket EPERM; printing
reaches its passing assertions before the unchanged LeakSanitizer ptrace
failure. Exact commands, logs and lead acceptance reruns are in the worktree's
`build/codex/fx-dlreopen-report.md`. These are host results, not integrated-image
or hardware qualification.
