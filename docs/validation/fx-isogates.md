# Beta ISO release gates

`config/release-gates.json` is the versioned lead-owned inventory. Each gate
has an ID, kind, exact command or manual procedure, required flag and bindings.
Host suites bind to the source commit. All other gates bind to both the public
Base disk and Setup ISO SHA-256 values. Manual VM and hardware records identify
the tested configuration and observations in their notes.

The initial inventory requires the canonical public build's T1 checks, the
build-manifest/public-input audit, the full host sweep, boot smoke, all 84
`acc-t23` cases including the self-test, all `f9-setup-install` cases and the
existing security, LAN, installer, disk and game acceptance suites, individually
named in the inventory. It also requires separate CD boot and install records
for VirtualBox, VMware and QEMU, and records for different early and late BIOS
PCs. `f9-setup-real` is the executable real-CD boot gate; the historical
`f9-cd-smoke` definition has `image: setup-cd` and is not accepted by the current
canonical runner. It is not listed as an executable gate.

## Source research and repository comparison

The directive names repository implementations, rather than external primary
specifications. The following primary sources informed the format:

- [SLSA provenance](https://slsa.dev/spec/v1.2/provenance) describes tracing an
  artifact to its origin. Decision: identify the actual media by digest and
  host checks by source commit. These local operator records are not a SLSA
  attestation or a cryptographically authenticated statement.
- [Python hashlib](https://docs.python.org/3/library/hashlib.html) defines
  SHA-256 and incremental hashing. Decision: use SHA-256 for canonical JSON
  snapshots and gate/suite definition fingerprints.
- [Python JSON](https://docs.python.org/3/library/json.html) documents sorted
  keys and resource concerns when parsing untrusted JSON. Decision: use sorted,
  compact JSON for fingerprints and cap each JSON input at 64 MiB.
- [Python datetime](https://docs.python.org/3/library/datetime.html) distinguishes
  timezone-aware instants. Decision: store and validate UTC recording timestamps.

`run.py` emits `summary.json` with embedded per-case verdicts and actual image
hashes. It resolves prerequisites and expands F1 probe aliases. Its smoke has
two `boot` IDs on different profiles, so case identity includes ID, profile,
attempt and boot kind. `acceptance.verdict` examines only the rows it receives;
its success alone cannot establish that every declared case was run.
The recorder therefore checks complete suite coverage, including prerequisites,
and rejects any failing or not-run row, even a nonblocking or pending row.
It also requires the live-browser row and the exact DOS-extender certificates
used by `dos_extender_matrix.coverage` for `acc-t23`. It reads verdicts and
identity fields only; it does not execute tests or re-evaluate guest behavior.

## Recording and reporting

Use the hashes from the audited public manifests. Set `DISK_SHA`, `ISO_SHA`
and `SOURCE_COMMIT` to their full lowercase values. Run `date -Iseconds` before
recording, following the repository timestamp rule. Commit inventory and suite
changes before collecting evidence for a release.

```bash
# Existing full runner output; no test is launched by this command.
python3 scripts/release_gates.py record \
  --gate acc-t23 --summary build/test-runs/acc-t23/summary.json \
  --disk-sha256 "$DISK_SHA" --iso-sha256 "$ISO_SHA" \
  --source-commit "$SOURCE_COMMIT" --by lead

# Host/static/manual gates: attest the result after reviewing the run/log.
python3 scripts/release_gates.py record \
  --gate physical-early-bios --result PASS --by lead \
  --disk-sha256 "$DISK_SHA" --iso-sha256 "$ISO_SHA" \
  --source-commit "$SOURCE_COMMIT" \
  --note 'Machine and BIOS identity; CD boot, installation, self-test and cold boots passed; log locations'

python3 scripts/release_gates.py report \
  --disk-sha256 "$DISK_SHA" --iso-sha256 "$ISO_SHA" \
  --source-commit "$SOURCE_COMMIT"
```

`--output PATH` can supply an existing host/static log location. A non-runner
record requires either an output path or a short note, and always `--by`.
Valid results are `PASS`, `FAIL`, `INCOMPLETE`, `NOT RUN` (quote the last in a
shell). Runner gates require `--summary`; `--result` cannot override them.
The CLI returns 0 after recording any valid verdict, 0 for a ready report,
1 for a blocked report and 2 for invalid input. `report --json` emits the same
readiness result as structured JSON. No action executes inventory commands.

Each recording creates `build/release-evidence/<random-id>/record.json`:

| Field | Meaning |
| --- | --- |
| `schema_version` | 1 |
| `gate_id`, `result` | Inventory gate and verdict |
| `recorded_at`, `recorded_by` | UTC recording date and operator |
| `hashes` | `disk_sha256`, `iso_sha256`, `source_commit` |
| `output`, `note` | Original output location or manual observation |
| `definition_sha256` | Gate definition plus suite/prerequisite definitions and extender pins |
| `problems` | Coverage/verdict/media problems derived during import |
| `runner_sha256` | Runner-only fingerprint of retained `runner.json` |

Runner records retain an adjacent JSON summary snapshot, because later runs
overwrite summaries and prune passing directories. They copy no media or
captures. The check verifies the snapshot hash and recalculates coverage from
the recorded verdicts. The paired ISO hash on a disk-only suite, and paired
disk hash on an ISO-only suite, are explicit lead assertions; the runner's
actual tested media hash is independently compared with the relevant value.
Existing release input audits independently verify that the ISO was built
from exactly the packaged disk and source commit.

The newest record matching the gate definition and required identity wins.
A later failure supersedes an earlier pass; a run on other media does not.
Missing or stale records, malformed records, incomplete coverage and changed
snapshots block readiness. Changing a command, required flag or suite definition
invalidates earlier evidence for that gate. Optional gates remain visible but
need not pass. Local operator files must be trusted and preserved by the lead;
hashes detect accidental snapshot changes, not malicious rewriting by someone
with access to the evidence store.

`release_stable.py` reads the inventory and suite definitions from the packaged
source commit, so editing an uncommitted inventory cannot relax publication.
Both release modes print the gate table. Real publication refuses before tag
transport or packaging unless every required gate passes. Dry runs continue
through the existing audits when evidence is missing, stale or invalid; all
existing licence, source, private-payload and approval checks retain their
original behavior and can still refuse a dry run. Gate readiness grants no
publication approval, and the suspended release policy remains unchanged.

## Round 2: LAN profiles and installed fixture lineage

`lan_runner.run_pair` and `lan_live.run_group` retain boot profiles at
`guests[*].evidence.qemu.profile.name`, without a parent QEMU profile.
Decision: derive the case profile from every guest and reject missing or
conflicting guest profiles, including disagreement with any parent profile.
Keep the existing profile/attempt/boot identity and full coverage requirements.

The installed fixture is an offline raw conversion of a retained runner
overlay; its digest differs from the public disk. The primary
[QEMU image utility documentation](https://www.qemu.org/docs/master/tools/qemu-img.html)
specifies JSON backing-file information and content comparison across formats.
Decision: record lineage only after verifying the stopped source run's overlay
digest, its actual raw backing file and digest, and `qemu-img compare` equality
of the converted fixture with that overlay. This checks content, rather than
trusting a caller-supplied base digest. No guest or image build is needed by
the recorder. Inputs must be idle; hash checks repeat after comparison.

After the existing offline conversion, record its lineage locally:

```bash
python3 scripts/test/fixture_lineage.py --result "$SOURCE_RUN/result.json" \
  --fixture "$FIXTURE_DISK" --base-image "$PUBLIC_DISK"
```

This writes `$FIXTURE_DISK.lineage.json` with `schema_version: 1`,
`base_disk_sha256`, `fixture_sha256`, and `source_result_sha256`.
The runner copies a valid, fixture-matching record to `image.lineage` for
`base_image` cases. Missing/invalid sidecars do not change test execution or
verdicts, but cannot qualify release evidence. Old fixtures need their retained
source overlay and matching public backing disk; an unverifiable fixture must
be recreated from the release disk. Nested fixture derivations are refused.

The release gate requires the lineage base to equal the release disk and the
fixture digest to equal the runner's tested image digest, even if a fixture
claims the public disk digest directly. The paired ISO binding remains exact.
This remains trusted local evidence under the existing operator trust boundary;
the record is not an authenticated attestation. Payload details stay local.

## Round 3: pending cases counted through named evidence (fx-secusers2)

Lead decision 3 of fx-secusers2 (2026-12-19): a pending case of a QEMU suite
counts for its gate only through the host tests it names
(`pending.host_tests`), which must have passed in the `host-sweep` record of
the same source commit, and through the further gates it names
(`pending.evidence_gates`). The rule, its limits and the reasons are in
[test architecture](../design/test-architecture.md#security-runtime-cases-amendment-sec-user-06-2026-10-28).
The recorder change:

- `runner_result` takes the report's evidence lookup. Without it (at
  `record` time) such a case keeps the runner's own verdict, so a
  `sec-users` record stays INCOMPLETE while its pending cases did not run.
  `report` checks the stored verdict against the snapshot as before, then
  applies the evidence of the identity it reports on. The PASS row names the
  counted cases; a missing, failed, incomplete or stale evidence record names
  the case and the gate.
- Evidence gates are non-runner gates (host suite, static image check,
  virtual machine import, physical machine). A runner gate or an unknown id is
  never evidence.
- The inventory gains two required gates: `t23-standby-resume` (physical
  machine; sec-users su-10-resume) and `h06-fork` (host suite; sec-users
  su-r1-dos, the INT 25h/26h/7305h cell that `make test-host` skips).
- Amended 2026-12-23 (owner decision, 1.0.0-beta.1 published on 25 December
  2026): the physical-machine gates `t23-standby-resume`,
  `physical-early-bios` and `physical-late-bios` are optional; sec-users
  su-10-resume counts through its host tests. 34 of the 38 gates are
  required.
- Amended 2026-12-25 (owner decision, 1.0.0-beta.1): `f5-titles`,
  `f5-installers` and `f5-play` are optional. Their cases wait for the
  calibrations and reference runs the owner left out of the ISO on 19
  December. 31 of the 38 gates are required. On the same day the owner
  approved carried evidence for the release candidate: the QEMU suite and host
  suite PASS records of the previous candidate stand for the new one through
  carry records (`docs/release-process.md`, "Carried evidence"). Only the
  suites touched by the fixes, f9-update, acc-installers, the image checks,
  the boot smoke and the CD VM gates run again.
- Amended 2026-12-25, later the same morning (owner decision: publish
  1.0.0-beta.1 today, the remaining checks follow after publication; what
  matters is that the system boots and installs): only `public-t1`,
  `build-manifest`, `f0-smoke`, `host-sweep`, `h06-fork`, `qemu-cd-boot` and
  `qemu-cd-install` are required for 1.0.0-beta.1. The other 31 gates stay in
  the inventory as optional and stay visible in the report; they run on the
  published media after publication.

Record them like any other host or manual gate, after reviewing the run:

```bash
python3 scripts/release_gates.py record \
  --gate h06-fork --result PASS --by lead \
  --disk-sha256 "$DISK_SHA" --iso-sha256 "$ISO_SHA" \
  --source-commit "$SOURCE_COMMIT" --output "$H06_FORK_LOG"

python3 scripts/release_gates.py record \
  --gate t23-standby-resume --result PASS --by lead \
  --disk-sha256 "$DISK_SHA" --iso-sha256 "$ISO_SHA" \
  --source-commit "$SOURCE_COMMIT" \
  --note 'T23 identity; password on resume armed, Stand by, wake; locked before any frame; wrong password refused, right one resumed; log lines'
```

`tests/host/test_release_gates.py` covers pass, missing, failed or incomplete
host sweep, another commit, a changed sweep definition, the hardware record
missing, on other media, failed and present, and the outcomes the evidence
can never change (a failing row, a conflicting embedded verdict, a non-pending
`not_run`, a required pending case, a declaration without host tests, stale
media, an unknown or runner evidence gate). It also covers carries: counted
only without a candidate record, refused for image, VM and physical gates and
for the same identity or an empty approval; the source verdict kept; a changed
definition leaves them stale; no chaining; invalid carry files block; and a
carried host sweep for pending cases and for `host_sweep_record`.
