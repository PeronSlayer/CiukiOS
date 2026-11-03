# fx-beta-wan: Real-internet browser qualification and certificate refusal in acceptance

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-wan`, branch `wt/fx-beta-wan` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 9, 17, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 9: Add a real-internet browser qualification gate

**Blocks:** B1 real sites. **Type:** acceptance/physical qualification.

**Evidence:** `tests/suites/acc-t23.json:2293` and `:2418` use local site snapshots at `https://fixture.test/site/...` through a test CA/DNS fixture. `docs/validation/f6-24-fetch.md:43` explicitly leaves live internet/physical e100 open; its tested WAN transfer was 32 KiB to an authored peer. Current TLS remains TLS 1.2 (`sdk/netsurf/port/tls.c:104`).

**Implement:** a complementary live-site operator gate using the private site list: normal DHCP/DNS/gateway, production CA store and RTC, redirects, assets, forms/navigation and usable rendering. Record per-site success or the precise TLS/HTTP/layout limitation. Keep snapshot tests for reproducibility; do not claim universal modern-web support or add TLS 1.3 without evidence a required site needs it.

**Primary sources:** [BearSSL supported protocols](https://bearssl.org/support.html), [X.509 validation](https://bearssl.org/x509.html), [NetSurf goals](https://www.netsurf-browser.org/about/).

**Host proof:** replay each observed server-chain/HTTP failure as a bounded fixture and preserve existing goldens. **Size:** M. **Runtime:** QEMU routed internet and T23 physical NIC/latency required.

## Audit item 17: Make certificate refusal part of candidate acceptance

**Blocks:** B1 correct HTTPS validation, B5. **Type:** acceptance.

**Evidence:** `sdk/netsurf/port/tls.c:84` checks RTC, host and entropy and installs the X.509 verifier. Negative certificate tests exist in f6-net (`tests/suites/f6-net.json:2249`), but the two browser cases selected by acc-t23 only expect trusted fixture pages. A green positive snapshot fetch cannot prove refusal.

**Implement:** include trusted-chain positive control and wrong-host, untrusted, expired/not-yet-valid, malformed-chain, bad-clock and entropy-unready cases in the candidate programme using the real native fetcher. Check that failed handshakes expose neither page content nor a successful download and offer no insecure bypass.

**Primary sources:** [RFC 5280](https://www.rfc-editor.org/rfc/rfc5280.html), [BearSSL X.509](https://bearssl.org/x509.html).

**Host proof:** existing DER/anchor/entropy tests plus negative-chain fixtures, request-transmission observations and production/test-anchor separation. **Size:** S–M. **Runtime:** QEMU required; T23 RTC UTC/local-time and entropy provenance required.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-wan-report.md`.
