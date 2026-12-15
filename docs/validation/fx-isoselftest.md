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
