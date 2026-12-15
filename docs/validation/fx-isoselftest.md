# ISO self-test and diagnostic export qualification

This lane supplies host oracles and executable installed-system cases. Guest
results belong to the lead and must identify the canonical ISO SHA-256. A host
test of the runner is not evidence that the ISO passed.

Sources and implementation decisions:

- `docs/directives/fx-isoselftest.md`, including the B6 audit in the lead
  checkout, require a real installation, matching final self-test reports,
  normal/Safe/Rescue exports, cancellation/removal and read-only Rescue.
- The complete `fx-logupload.md` in the logupload worktree and
  `ciukios-web/site/report/upload.php` define the protocol: `log`, `client`,
  `version`, `lang`, optional `description`; 32 MiB ZIP, 36 MiB request,
  `MANIFEST.TXT`, and `OK <eight uppercase hex digits>`. No server private
  configuration is read or copied.
- [RFC 7578 sections 4.1–4.4](https://www.rfc-editor.org/rfc/rfc7578.html#section-4)
  define multipart boundaries, part names, filenames and types. The local
  endpoint validates those independently of the guest's multipart producer.
- [RFC 9525](https://www.rfc-editor.org/rfc/rfc9525.html) requires verification
  against the reference hostname. Tests retain the production hostname and
  certificate verification. A fresh local CA and leaf are used only in the
  disposable installed profile's existing Trusted Roots store.
- [QEMU invocation, user networking](https://www.qemu.org/docs/master/system/invocation.html#network-options)
  defines `restrict=on` and `guestfwd`. Each diagnostic boot has an isolated
  user backend when a NIC is present. A guest-created HOSTS entry resolves the
  production hostname to 10.0.2.100, whose port 443 forwards only to a loopback
  TLS listener.
  There is no production endpoint request, endpoint override, global trust
  change, alternate kernel, build flag or certificate-verification bypass.
  The online checked/unchecked cases use the installed profile; Safe mode and
  the no-NIC case verify the offline result. Setup Rescue has no NIC in this
  suite, exercising offline collection without a personal trust store on CD.
  The existing production Setup host suite also checks Rescue's checked-box
  upload adapter against the exact published bytes.
- [QEMU disk images](https://www.qemu.org/docs/master/system/images.html)
  distinguishes logical disk contents from qcow2 allocation metadata. Rescue
  compares SHA-256 of every logical installed-disk byte through the runner's
  stopped, read-only export, before and after each Rescue boot.

The suite installs first, completes the normal first-boot wizard, then shares
only that installed qcow2 disk across cold launches. Each export boot receives
a fresh small USB FAT fixture. Successful exports are extracted after verified
teardown and checked with Python's independent ZIP/CRC reader, strict member
limits, manifest reasons, hardware/build identity and synthetic privacy
canaries. Cancellation/removal must preserve a previously complete bundle.
The fixture batch receives the profile path observed in the installed disk's
settings evidence as an argument; it does not depend on inherited environment
variable expansion. Synthetic crash data goes into that profile's own log
folder, which the production log service and Rescue both enumerate.
The self-test reuses the acc-t23 check census, skip policy and disk/serial
comparison, reading the installed partition rather than the ISO's boot image.

Run the host checks and guest command in `build/codex/isoselftest-report.md`.
The suite is `f9-iso-selftest`. A missing artifact, unexpected upload, missing
report, incomplete teardown or changed Rescue disk fails the case; it is never
converted to a pass or an allowed self-test failure.

Round 2 oracle decisions:

- Retain the exact report that passed the installed T-boot disk/serial oracle.
  Every later diagnostic boot must leave that installed file byte-identical.
  ZIP reports must equal that retained report after the existing schema privacy
  filter (`apps/hwreport/scrub.c`), with LF terminators as emitted by
  `bundle.c:line_out`; no arbitrary placeholders, missing lines, or partial
  manifest state are accepted. A small host adapter applies the production
  transformation to the retained input once; the existing testerlogs tests
  independently exercise the privacy policy. The exported report never supplies
  its own expected contents. The adapter uses the suite's fixed installed
  account/computer identities, matching Setup's input plan.
- Inventory all entries in the USB destination root before and after each
  operation, including file sizes and content hashes. Only a successful
  replacement of the root CIUKILOG.ZIP is allowed; cancellation/removal must
  preserve the whole inventory. Alternate ZIPs, temporary files, removed
  fixture files, and new directories fail.
- [RFC 5280 section 4.2.1](https://www.rfc-editor.org/rfc/rfc5280.html#section-4.2.1)
  specify key identifiers, constraints and usage. [OpenSSL's extension syntax](https://docs.openssl.org/master/man5/x509v3_config/)
  supplies explicit SKI and AKI for the local CA/leaf, critical CA constraints
  and key usage, and the leaf's serverAuth EKU and DNS SAN. Preserve strict
  verification: [Python's default SSL context](https://docs.python.org/3.14/library/ssl.html#ssl.create_default_context)
  enables VERIFY_X509_STRICT. Test the chain and hostname with strict OpenSSL
  verification without sockets, and exercise an SSL MemoryBIO handshake with
  strict verification even where the sandbox denies loopback binding.
