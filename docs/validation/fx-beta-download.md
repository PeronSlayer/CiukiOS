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
