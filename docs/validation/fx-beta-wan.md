# Browser WAN and certificate qualification

Research checked before implementation, 2026-11-03:

- [BearSSL supported protocols](https://bearssl.org/support.html): the upstream
  engine supports TLS through 1.2. Keep the port's TLS 1.2 floor and ceiling;
  record a required site's protocol failure rather than speculate about TLS 1.3.
- [BearSSL X.509](https://bearssl.org/x509.html): validate the server-provided
  chain, hostname and validity dates against preinstalled anchors and a known
  time. An omitted intermediate can fail; the port does not build arbitrary
  paths or fetch missing issuers. Keep bounded certificate capture.
- [RFC 5280 sections 4.1.2.5 and 6](https://www.rfc-editor.org/rfc/rfc5280.html):
  validity covers notBefore through notAfter; a trusted positive control is
  necessary beside refusal evidence. Never add an insecure exception.
- [NetSurf goals](https://www.netsurf-browser.org/about/): HTML/CSS standards,
  portability and a small footprint do not establish support for every modern
  site. Live rendering and interaction require operator evidence.

Repository evidence rechecked: `acc-t23` site 1/2 are rewritten local snapshots;
`f6:browser` always arms fixture DNS and a separate test trust store.
`tls.c` already refuses an unqualified clock and failed entropy before sockets,
and restricts the engine to TLS 1.2. Existing network tests cover negative DER,
anchors and entropy; the native browser harness previously covered only an
untrusted leaf and readiness. Snapshot goldens remain the reproducible tier.

The live gate uses a normal boot, DHCP/DNS/gateway and the production CA bundle.
It must never use `f6:browser`, fixture DNS, a proxy that terminates TLS, or a
test anchor. Private URLs and captures stay in ignored local files. A limited
site is recorded precisely and blocks qualification; the lead/owner decides
whether to change the requirement. No live result is inferred from a snapshot.

The deterministic candidate refusal cases use the existing fixture trust
profile. Date cases shift only the verifier's time after the real RTC gate:
one second before the fixture leaf's notBefore, and after its notAfter.
Clock/entropy faults can only force refusal, are armed by both the browser test
argument and the kernel's exact fixture selector, and cannot permit a handshake.
These injections test refusal, not physical clock calibration or entropy sources.
Review follow-up research checked on 2026-11-04 against the primary sources
above: certificate validity and secure randomness still belong to production
validation. Inject source 0 at the RTC provenance boundary and an EAGAIN return
at the entropy-read boundary, then let the ordinary TLS checks produce the
verdict. Regression mutations must demonstrate that removing either production
rejection makes its candidate case fail. The supervisor's trusted-logon record
and security session-desktop record replace the old direct-desktop boot marker;
the live probe accepts these current milestones before driving browser input.
The malformed fixture sends a bounded TLS 1.2 ServerHello/Certificate flight
containing truncated DER, without ever accepting an HTTP request.

## Operator procedure

1. Keep the complete required site list as a private JSON array of HTTP(S)
   URLs, for example in `legacy/local/wan-sites.json`. Do not replace it with
   public examples or the snapshot directory list. Set `CIUKI_WAN_SITES` to
   this file and `CIUKI_WAN_EVIDENCE` to a private evidence JSON path.
2. After the lead's canonical build, prepare the checklist (exclusive create,
   mode 0600; an existing report is never overwritten):

   ```sh
   python3 scripts/test/browser_wan.py prepare --sites "$CIUKI_WAN_SITES" --image build/f0/ciukios.img --evidence "$CIUKI_WAN_EVIDENCE"
   ```

3. On routed QEMU use `netsurf_probe.py` once per site, under the lead's
   required scope, with `--nic i82559er`, `--browser-wait 75` and a private
   `--actions` JSON plan. The probe uses normal boot, slirp DHCP/DNS/gateway,
   UTC RTC and production roots; no fw_cfg test request or fixture listener.
   The initial wait permits normal entropy collection but does not certify it.
   Plans contain at most 64 single-action objects: `url`, `text`, `keys`
   (QCode list), `click` ([x,y] in the 1024x768 desktop), or `wait` (0..60 s,
   at most five minutes total). Capture follows every action. Exercise links,
   redirects, asset loading, forms, Back/Forward and usable layout, and inspect
   the captures and serial fetch records. Use non-sensitive form data. The
   probe records observations; it never declares that a site passed.
4. Complete each `qemu-t23` observation. Supply final HTTP status/scheme,
   negotiated TLS (`TLS1.2` or `none`), measured route latency, operator and UTC
   observation date; confirm normal boot, production roots and no resolver
   override/TLS-terminating proxy. Each checklist answer needs a concrete
   observation in `detail`. `not_applicable` requires an explanation and is
   permitted only for redirects, assets and forms. Record unavailable features
   as `limited`/`fail` with the precise `tls`, `http`, `layout` or `network`
   limitation (including engine/HTTP error and missing functionality).
5. Run `python3 scripts/test/run.py acc-t23` (or `scripts/test/acceptance.sh`).
   A full run appends the required live QEMU gate to its summary. Absent,
   unanswered or mismatched evidence is incomplete/failing; positive snapshots
   cannot satisfy it. `--case` is focused diagnostic evidence and omits this
   aggregate gate. Intermediate checkpoints retain a pending live row, so an
   interrupted run cannot silently omit it. The eight `acc-https-*` cases run on the real native fetcher
   with e100, fixture DNS, and the separate test roots; all seven refusals need
   `status=0 bytes=0`, the correct verdict and the internal fetch-error page.
   Peer observations additionally require zero HTTP requests; clock/entropy
   faults require zero connections. Incomplete peer observations fail closed.
6. On the physical T23, repeat every live site on normal DHCP/DNS/gateway with
   the production store. Calibrate RTC against UTC, explicitly record whether
   CMOS stores UTC or local time and its signed UTC offset. Record the actual
   kernel RTC qualification and entropy source/readiness evidence, physical
   e100 and measured latency. A plausible date or a QEMU seed is insufficient.
   Add serial, screen and disk-log artifacts to each `t23` observation.
7. Run the final live/physical gate:

   ```sh
   python3 scripts/test/browser_wan.py check --sites "$CIUKI_WAN_SITES" --image build/f0/ciukios.img --evidence "$CIUKI_WAN_EVIDENCE"
   ```

The standalone check requires both environments; `acc-t23` requires routed
QEMU before the physical trial, avoiding a circular dependency on physical
evidence before the image is tested. Physical qualification remains pending
until the standalone check passes. A limitation blocks this gate; only the
owner/lead can decide to change a required-site criterion.

Evidence binds the full list, image and production CA bundle with SHA-256,
plus every artifact's hash. Artifact records are `{kind, path, sha256}`;
relative paths resolve beside the evidence JSON. All rows need serial and
screen evidence, physical rows also disk logs. Fixture serial captures are
rejected. Keep the full private evidence; exported summaries contain numbered
sites, outcomes and limitation classes, without URLs or operator text.

For every live server-chain/HTTP failure discovered, extract a bounded,
redistributable synthetic replay into the native host harness before fixing
the port; preserve original pixel goldens. Do not commit a private site's
content or pretend that a host HTTPS client qualifies CiukiOS. This delivery
observes no live sites, so there are no observed live failures to replay yet.
Host verification and the lead's exact runtime commands are in
`build/codex/fx-beta-wan-report.md`.
The LOGON startup and production clock/entropy rejection review follow-up is
recorded in `build/codex/fx-beta-wan2-report.md`.
