# fx-chunked: chunked HTTPS downloads at a fifth of the Content-Length rate

Date: 2026-11-09. Acceptance case `beta-download-chunked`
(`tests/suites/beta-download.json`, `acc-t23.json`), failing on every image
since img26.

## Evidence (img33 acceptance, QEMU `qemu-t23`)

| Route | Framing | TLS records per 4 KiB | Rate | `netsurf` CPU | user CPU per 4 KiB |
| --- | --- | --- | --- | --- | --- |
| `/dl/large` | Content-Length | 1 | ~400 KB/s, 32 MiB in 84 s | 652 per mille (62 kernel) | ~6 ms |
| `/dl/chunked` | chunked | 3 (size line, data, CRLF) | ~80 KB/s, constant | 772 per mille (19 kernel) | ~37 ms |

The guest was CPU-bound in both runs (idle 7 to 20 per mille). The chunked
rate stayed constant over the 87 s, so the cost is per event and does not
grow with the bytes already received (no O(n^2) buffer shifting). The cost
was in user space. After 7,077,888 bytes the server's 5 s write timeout
expired and closed the connection (`errno=104`, `download event=transport-error`).

## Root cause

The work done per browser UI turn depended on how many TLS records the
server sent, not on how many bytes it sent:

1. **Transport, one record per turn.** `ciuki_net_poll` runs once per UI
   turn (`fetch_fdset` calls `poll_fetch` from `gui.c`'s main loop), and
   `transfer()` (`sdk/netsurf/port/net.c:566-587` before the fix) pumped
   BearSSL once and fed at most one decrypted record to the HTTP parser.
   BearSSL holds one record at a time. `recvrec_buf` exposes only the rest
   of the current record (5 header bytes, then the record body), and only
   while no plaintext is pending (`third_party/bearssl/src/ssl/ssl_engine.c:566-595`,
   BearSSL 0.6). The Content-Length route therefore moved 4 KiB per turn
   and the chunked route moved 4 KiB per three turns. The plain-HTTP path
   already reads up to 16 KiB per turn.
2. **Two `recv` calls per record.** `ciuki_tls_pump`
   (`sdk/netsurf/port/tls.c:241` before the fix) received directly into
   that record window: one call for the header and one for the body, so
   the system-call count followed the record count (host measurement
   below: 1,538 per MiB chunked, 514 per MiB Content-Length).
3. **A full repaint on every turn for an unknown length.** `du_progress`
   (`apps/libdeskui/dialog.c:327` before the fix) treated every call with
   `total == 0` as a change. The browser's download dialog calls it on
   every turn (`downloads_poll` in `ciuki_chrome_render`). A chunked
   response has no length, so each turn repainted the dialog and declared
   full-canvas damage (`ciuki_chrome_render`, dialog branch), which forced
   a full-window present. That included the turns that carried only a
   6-byte size line or a CRLF. The indeterminate bar is drawn without a
   phase (`draw_progress` passes 0), so these repaints changed no pixel.
   With a known length, the dialog repaints only when its text changes.

Causes 1 and 3 together explain the ratio. Content-Length gave about one
data turn and one repaint per 4 KiB. Chunked gave at least three turns and
three full repaints per 4 KiB, plus a repaint on every turn that waited on
a partial record.

Candidates checked and excluded:

- The chunked decoder (`sdk/netsurf/port/http.c`) is a byte state machine.
  It does no buffer shifting beyond one bounded `memmove` per drain and no
  per-chunk allocation, and on the host it costs the same CPU per MiB as
  the Content-Length route.
- The download writer (`download_store.c`) buffers 64 KiB writes for both
  routes. `download_throughput_test.c` already covers the chunked framing.
- The lwIP receive window (`TCP_WND` 65535, asserted in
  `download_throughput_test.c`) is the same for both routes. The receiver
  was CPU-bound, so the window was never the limit.

## Fix

- `net.c` `transfer()`: pump and feed records in a loop until one of these
  happens: the turn's 16 KiB wire budget is spent, the socket has nothing
  more, the parser holds a pending slice, the response ends or fails, or
  16 KiB of decoded body has been delivered this turn. A turn now has the
  same bound as the plain-HTTP read: at most 16 KiB of wire data and fewer
  than two 16 KiB body slices.
- `tls.c`: add a 16 KiB ciphertext read-ahead (`CIUKI_TLS_READ_AHEAD`).
  One `recv`, limited to the budget, fills it, and the records are cut from
  it. The budget counts ciphertext handed to the engine. Read-ahead bytes
  count as pending input (`ciuki_tls_pending_input`), so a kept-alive
  socket that holds them is not reused, as before with `MSG_PEEK`. The
  rule against input arriving before the request is sent is checked when
  the bytes reach the engine. This matches OpenSSL's `read_ahead` mode,
  which "read[s] as many input bytes as possible (for nonblocking reads)".
  OpenSSL notes that read-ahead changes what `SSL_pending()` reports. The
  CiukiOS equivalent is `ciuki_tls_buffered`: `ciuki_net_timeout` returns 0
  while read-ahead bytes remain, so the browser does not sleep on a socket
  that will not signal again.
- `dialog.c`: an unchanged indeterminate progress call no longer counts as
  a change. Changed text, value or total still repaints. The f2-86
  assertion that "unchanged indeterminate values still animate" described
  behaviour that never existed (the bar has no phase) and was replaced.

The fixture is unchanged. The fixture's 5 s write timeout is stricter than
common servers (nginx `send_timeout` defaults to 60 s, measured between
two successive writes), but it was not raised: after the fix the chunked
route has the same turn and `recv` cost as the Content-Length route, which
already passed within the 5 s limit.

## Host measurement (`tests/host/netsurf/tls_record_turns_test.c`)

The test runs the production `net.c`, `tls.c` and `http.c` with real
BearSSL on both ends. The server writes the fixture's record pattern
behind a 64 KiB window, 4 MiB per route. One `ciuki_net_poll` call counts
as one UI turn.

| Code | Route | turns/MiB | recv/MiB | max body per turn |
| --- | --- | --- | --- | --- |
| before | Content-Length | 256.5 | 514.2 | 4096 |
| before | chunked | 768.8 | 1538.8 | 4096 |
| after | Content-Length | 73.5 | 74.0 | 16384 |
| after | chunked | 73.5 | 74.0 | 16384 |

The test fails on the old code, at `chunks.turns*4<=length.turns*5`.

## Sources

- RFC 9112 section 7.1, chunked transfer coding:
  https://www.rfc-editor.org/rfc/rfc9112#section-7.1. Chunks are
  "length-delimited buffers" of framing. The decoding algorithm in 7.1.3
  joins chunk-data in order, so chunk and record boundaries carry no
  meaning that would justify per-record work.
- RFC 5246 section 6.2, TLS 1.2 record layer (plaintext fragment at most
  2^14 bytes): https://www.rfc-editor.org/rfc/rfc5246#section-6.2
- BearSSL 0.6 (`third_party/bearssl`, https://bearssl.org/):
  `ssl_engine.c` `recvrec_buf`, and the `br_ssl_engine_recvrec_buf` and
  `recvapp_buf` documentation in `inc/bearssl_ssl.h`.
- NetSurf 3.11 `content/fetch.c` (`fetch_fdset` polls the fetchers once per
  call; `SCHEDULE_TIME` is 10 ms, `FDSET_TIMEOUT` is 1000 ms), and the
  CiukiOS patch `sdk/netsurf/patches/0003-native-fetcher.patch`
  (`ciuki_fetch_pump` once per `framebuffer_run` turn).
- OpenSSL `SSL_CTX_set_read_ahead`:
  https://github.com/openssl/openssl/blob/master/doc/man3/SSL_CTX_set_read_ahead.pod
- nginx `send_timeout`:
  https://nginx.org/en/docs/http/ngx_http_core_module.html#send_timeout

## Still open (QEMU evidence by the lead)

Run `beta-download-chunked` and `beta-download-large` (the `acc-t23` items)
on an image that contains this change. Look for these records:

- `[netsurf] download event=complete bytes=33554432` and
  `saved bytes=33554432` for `chunked`, with no `stage=error` and no
  `transport-error`.
- Chunked `download event=progress` lines advancing at a rate comparable
  to `large`: at least 300 KB/s, where img33 showed ~80 KB/s.
- `[cpu] top=netsurf#...`: user CPU per MiB for chunked close to large.
  Fewer turns per MiB should also lower large's ~650 per mille.

## Correction 2026-11-12: read-ahead removed

- **Symptom:** from the merge of this lane, `beta-download-large` ran at about 74 KB/s and timed out at about 6.5 MB of 32 MiB.
- **Measurements:**

  | Build | Result |
  | --- | --- |
  | 295eb10e2 alone | PASS: 32 MiB in 85 s |
  | 295eb10e2 plus this lane's three `sdk/netsurf/port` files | FAIL: 6.6 MB in 90 s |
  | the same with the `tls.c` read-ahead reverted, `net.c` loop kept | PASS, Content-Length 32 MiB in 67.6 s; `beta-download-chunked` PASS, 32 MiB in 97.3 s |

- **Cause:** the read-ahead drained the socket into a user buffer, so the buffered records no longer raised `POLLIN`. The UI loop waited for its next timer before processing them.
- **Change:** `ciuki_tls_pump` reads into BearSSL's record window again, so unread input stays in the socket. `ciuki_tls_buffered` is always false.
- **What remains:** the multi-record loop in `transfer()`. It moves the 16 KiB per-turn bound to records of any size. `tls_record_turns_test` measures 73.5 turns/MiB for both framings, and 551 or 1575 `recv` calls/MiB.
