# Desktop host suite reconciliation (fx-desk50)

Primary-source research before implementation:

- [Microsoft DDK Q75008](https://jeffpar.github.io/kbarchive/kb/075/Q75008/)
  describes display ownership and saved VM display state. Windows 98 policy
  comes from the local Resource Kit chapter 25, `wrkc25_3.htm`, Running Games:
  Screen > Usage > Full-screen selects full screen at each start. This is the
  Windows 9x V86 model. It does not describe NTVDM.
- [Twemoji 16.0.1](https://github.com/jdecked/twemoji/tree/v16.0.1)
  specifies CC-BY 4.0 graphics and MIT code; retain both new credit rows.
- [UTS #51 revision 27](https://www.unicode.org/reports/tr51/tr51-27.html)
  distinguishes emoji presentation and sequences from text presentation.
  Generated emoji keys use the colour atlas, not the system text font.
  [CLDR 46 annotations](https://github.com/unicode-org/cldr/tree/release-46/common/annotations)
  provide the generated picker metadata; those records are not UI literals.

Repository findings and decisions: the shipped game catalog now explicitly
requests FULL usage; saved user properties override that default. Existing
window/graphics lifecycle replays must select their intended usage explicitly,
with separate coverage of the shipped full-screen default. Keep timeout,
refusal, focus and quota assertions. Staging-only icon/thumbnail tests must
stub the newly introduced emoji payload producer as an unrelated dependency.
Exclude only generated `apps/desktop/emoji_data.inc` using `lint_exclude`;
keep scanning all handwritten desktop strings. The text-font coverage audit
must likewise distinguish those atlas keys from font-rendered strings.
Split the adjacent clipping guards in the emoji painter so GCC can compile
the production renderer under `-Werror` without changing its geometry.

Verification details, frame comparisons and unresolved integration work are
recorded in `build/codex/fx-desk50-report.md`.

Host results: all 64 l10n tests pass, including lint/catalogs and the full text
fit audit. Desktop discovery runs 409 tests (174 failures, 53 errors, 8 skips)
and is not a green gate in the sandbox. Original loading/recovery/quota/network,
About pins, icon/staging, font coverage, native production and V3 checks pass;
the error-window scenario assertions pass before LeakSanitizer teardown fails.
All 13 failure/error records in the final 15-test focused rerun are associated
with LeakSanitizer fatal diagnostics; the shipped FULL replay and five SDK
compile/link checks pass. The independent local-socket probe returns EPERM for
both AF_UNIX socket pairs and TCP loopback, and an i386 fixture receives SIGSYS.
The lead must rerun desktop discovery with those host facilities available.
No ABI/SDK source headers, panic paths or image builds changed in this work.
