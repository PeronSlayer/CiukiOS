# fx-hwhook: Collect logs hardware ledger hook

Validated 2026-11-25 in `wt/hwhook`, following the complete
`docs/directives/fx-hwhook.md` and the supplied hook patch and lead report.

`hr_collect_prepare` formats `HARDWARE/HWMANIFEST.JSON` from the same native
inventory as the text report. `hr_collect_save` supplies it as the third
`hr_bundle_extra`, so it passes through `hr_scrub_text` like the other generated
records. The desktop build links `hwmanifest.c`; collector cleanup frees the
manifest. Publication, cancellation and medium checks keep their existing paths.

The first collection fixture exposed a privacy-filter gap: JSON SMBIOS vendor
`IBM` became `<user>` when an account had that name. The filter now recognises
the formatter's bounded, printable JSON records, preserves keys and punctuation,
and applies the existing hardware-record policy to hardware identity values.
PCI/USB IDs, revision, class, location and fixed bus names survive even when
an account matches them. Hex build provenance stays intact. Other strings,
including binding reasons, still use the ordinary field/value privacy filter.
Escaped or control-containing input falls back to the existing prose filter;
this is support for the formatter's restricted output, not a general JSON parser.

Research and implementation decisions:

- [Microsoft, Identifiers for PCI devices](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices)
  defines vendor/device, subsystem and revision specificity. Preserve the
  existing manifest's full identities through filtering; add no new inventory
  fields and infer no support from a driver binding.
- [RFC 8259, JSON](https://www.rfc-editor.org/rfc/rfc8259)
  defines object keys and quoted string syntax. Filter string values without
  scanning structural keys as personal prose. The existing formatter substitutes
  quotes/backslashes and never emits control characters in strings.
- Read-only Windows 98 Resource Kit `wrkappi_3.htm` (hardware compatibility)
  and `wrkc31_5.htm` (hardware registry/Plug and Play) distinguish hardware
  enumeration from compatibility. The hook exports observations only; no
  qualification result is invented. The hook directive names no additional
  primary source or architecture change.

Host evidence: `tests/host/test_testerlogs.py` passes all three tests with
ASan/UBSan, including an actual collector ZIP accepted by `hwledger.py ingest`
and converted into S3 Savage evidence. The fixture checks preserved SMBIOS and
PCI/USB identity, removed personal names/addresses, compact output, missing
manifest accounting, cancel, full disk, medium change and concurrent/atomic
publication. Privacy regressions also cover an account named `ffff` or `pci`,
filtered JSON reasons and bounded input without a terminating NUL.
`tests/host/test_hwledger.py` passes all 14 tests. `collect.c`, `scrub.c` and
`hwmanifest.c` compile with `ciuki-cc`, warnings as errors and
`-Wframe-larger-than=4096`. No ABI/public SDK changes, new panic paths or
vendored code. No image/QEMU/hardware evidence claimed.

Leak detection was disabled only through the explicitly authorised command-line
environment in this sandbox. Exact commands, results and outside-sandbox reruns
are in `build/codex/hwhook-report.md`; the lead must rerun both suites with
LeakSanitizer enabled. No H1 gates were run.

Integration round (2026-11-25): retained both the round-3 adapter assertions
and the manifest-to-ledger fixture when resolving the test conflict. The merged
collector still passes the manifest through the ordinary generated-text privacy
filter. Round-3 privacy/publication regressions and ledger ingestion pass
together (5 testerlogs tests, 14 hwledger tests). The incoming VMware driver's
`vmwaresvga` tag was added to the existing device-record class and the exact
declarative display-tag allowlist was kept current; tag coverage remains enforced.
All four collector/filter/formatter/bundle sources compile for i686 with warnings
as errors and the 4 KiB frame limit. An additional display-name policy test fails
on incoming R300/Radeon KMS sources outside this hook; details and lead rerun
commands are in the report's Integration round section. LeakSanitizer/H1 and
image/hardware evidence remain outside this sandbox run.
