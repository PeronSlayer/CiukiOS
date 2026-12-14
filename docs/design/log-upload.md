# Collect logs upload

The live protocol is specified by `docs/directives/fx-logupload.md`, including
its Server protocol section. The endpoint is fixed to HTTPS ciukios.com port
443, `/report/upload.php?client=ciukios&lang=en` (or `it`). No redirect or
plaintext fallback is followed. The manual fallback is `CIUKI_REPORT_URL`.

Research and implementation decisions:

- [RFC 7578 sections 4.1–4.5](https://www.rfc-editor.org/rfc/rfc7578.html):
  use CRLF multipart delimiters, named Content-Disposition parts, a fixed
  `CIUKILOG.ZIP` filename and application/zip. Choose a boundary absent from
  all supplied values and ZIP bytes. Send text as UTF-8. Never send website.
- [RFC 9112 sections 6–7](https://www.rfc-editor.org/rfc/rfc9112.html):
  send a known Content-Length, request Connection: close, and use the
  existing browser HTTP parser for length, chunked and close-delimited
  replies. Bound response body and headers. Accept only the specified status
  and ASCII reply grammar; never display server-supplied prose.
- [BearSSL API, initialization, SNI and generic I/O](https://www.bearssl.org/api1.html):
  reuse `sdk/netsurf/port/tls.c`, `ciuki_tls_create_anonymous("ciukios.com", NULL, 0, ...)`
  with the generated system CA anchors and existing trust-store handling.
  Keep hostname, RTC provenance, chain and date checks enabled. Nonblocking
  socket/TLS turns have a monotonic deadline and cancellation checks even
  when the socket keeps making progress.
- [BearSSL client certificate API](https://bearssl.org/apidoc/bearssl__ssl_8h.html)
  documents that configured single RSA/EC identities are sent when requested.
  The existing browser constructor loads hostname-bound personal identities;
  the upload must instead use a private port constructor that never loads or
  configures one. It shares all server-verification, trust, clock and entropy
  setup with the browser constructor. Browser client authentication stays
  enabled for its existing callers.
- [RFC 5246 section 7.4.6](https://www.rfc-editor.org/rfc/rfc5246#section-7.4.6):
  a client without a suitable identity sends an empty certificate list when
  asked. Leave BearSSL's client-certificate handler unset for uploads, so no
  personal chain or key can be used, even if bound to ciukios.com.
- [BearSSL X.509 validation](https://www.bearssl.org/x509.html): preserve the
  intended host name and normal chain/time checks. Do not treat a wildcard
  certificate as authority for the apex unless its names actually match.
- [lwIP 2.2.1 socket API source](https://raw.githubusercontent.com/lwip-tcpip/lwip/STABLE-2_2_1_RELEASE/src/api/sockets.c)
  and the repository's `src/kernel/net/lwip/sockets.c`: use O_NONBLOCK,
  EINPROGRESS, poll and SO_ERROR; retain the cancellable native DNS query.
  `route_snapshot_core` in `stack.c` supplies the existing default-route
  observation. A configured route is a precondition, not proof of Internet
  reachability; connection/DNS failures still produce a visible result.
- Windows 98 Resource Kit, chapter 27, “Using Windows Report Tool”, local
  `build/rskt/wrkc27_2.htm`: the support-report workflow gathers diagnostic
  data in an explicitly opened reporting tool and retains a saved archive
  as the offline alternative. CiukiOS keeps that workflow, with the owner's
  checked-by-default visible consent and HTTPS policy from fx-logupload.

The desktop collector snapshots its checkbox and description before saving
and runs upload in its existing worker. Rescue exposes the same choice on its
open page; upload runs only after successful USB publication, using those
exact scrubbed ZIP bytes. Rescue also uses a worker while the UI thread pumps
input and painting. Closing or Cancel stops the operation. Headless collection
never uploads. The ZIP is retained on every outcome.

One operation has a 120-second deadline covering both attempts, including DNS,
connection, TLS, transfer and response. Connection/TLS failures get at most one
retry as required by the endpoint contract. A parsed 4xx status suppresses
retry even if its body is truncated. A transport failure while receiving a
non-4xx response (including a partial 200 reply) still gets the single retry;
completed HTTP responses, invalid replies, offline, cancellation and local
file errors are not retried. [RFC 9110 section 9.2.2](https://www.rfc-editor.org/rfc/rfc9110#section-9.2.2)
warns against generic POST retries; this uploader follows the explicitly
mandated endpoint policy, bounded to two attempts total. A lost reply can
therefore create two server reports; there is no server idempotency field in
the deployed protocol. There is no queue or subsequent automatic retry.

The ZIP limit is 32 MiB; description is valid UTF-8, at most 4000 characters,
and version at most 100. Only the already filtered archive and explicitly
entered description are transmitted. No ABI or public SDK extension is needed.

Round 3 stack budget: the SDK inherits the canonical i686 flags and 4096-byte
frame limit from `scripts/build_kernel.py`. [Clang's frame diagnostic](https://clang.llvm.org/docs/DiagnosticsReference.html#wframe-larger-than)
measures generated frames, so the upload host suite must compile objects with
those flags rather than only checking host syntax. [Clang's cross-compilation
guide](https://clang.llvm.org/docs/CrossCompilation.html) requires explicit
target headers; the test uses the SDK sysroot (an existing read-only SDK can be
selected with `CIUKI_LOGUPLOAD_SYSROOT`) and the application's build includes.
Allocate one 16448-byte streaming buffer per upload, share it between boundary
scanning and both transfer attempts, and free it on every exit. Keep each read
at 16384 bytes and retain the boundary carry so delimiters spanning reads are
still excluded, as required by RFC 7578 section 4.1 above. Streaming-buffer
allocation failure uses the existing localized upload-start error; it never
terminates the app.
