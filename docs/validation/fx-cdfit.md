# Setup CD capacity investigation (fx-cdfit)

Checked on 2026-11-16 against revision `16ab570de58f5430566a5053a0e6d9e0b0281b3d`.
No media format, payload, reserve policy or runtime code was changed. The directive
requires sized options rather than an implementation choice when a size decision
is unavoidable. The CD remains over capacity pending that decision.

## Research and repository comparison

- [Microsoft FAT specification, section 3.5](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  determines FAT32 by its data-cluster count (at least 65,525).
  `scripts/build_cd.py:plan_geometry` plans 79,989 clusters here, so the FAT32
  minimum is not the limiting factor.
- [El Torito 1.0, sections 2.2 and 4.1](https://www.ardent-tool.com/storage/specscdrom.pdf)
  defines the hard-disk boot image and emulated drive geometry.
  [SeaBIOS 1.16.3, cdrom_boot/cdemu_read](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/cdrom.c)
  derives geometry from partition-entry ending CHS and reads 512-byte slices
  from CD blocks. The builder currently preserves whole 255-by-63 cylinders
  and whole CD blocks: its granule is four cylinders, or 32,901,120 bytes.
- [ECMA-119, fourth edition, sections 6.4.4 and 6.4.5](https://ecma-international.org/wp-content/uploads/ECMA-119_4th_edition_june_2019.pdf)
  defines contiguous non-interleaved file sections and their data length.
  The declared boot-image file occupies its complete extent in the ISO;
  unused FAT capacity and local staging hard links do not remove that extent.

## Exact reconciliation

The old CD manifest belongs to `6f2f5b2c894a4dbb0d34b4e36f1be1d746890ca6`.
The current input disk SHA-256 is
`69dc0b923003c1a6dff1ff478e6bf5bf09ec64c665b07f6726d11b8915e0d2e3`.
The host staging path was stopped immediately before `build_boot_image`;
no canonical boot image or ISO was produced by this investigation.

| Item | Bytes |
| --- | ---: |
| Old completed ISO | 736,100,352 |
| Boot image change: 493,516,800 to 361,912,320 | -131,604,480 |
| Full bank added to ISO tree, rounded to 2,048-byte blocks | +148,400,128 |
| Other numbered component changes, rounded | +43,008 |
| Source archive changes, rounded | +34,816 |
| Licence changes, rounded | +2,048 |
| Current completed ISO size from the lead's failed build | **752,975,872** |
| Increase | **16,875,520** |
| Excess over 737,280,000-byte limit | **15,695,872** |

The full bank occurs once, as `COMPONEN/F0001690.BIN`, with 148,398,306
bytes and SHA-256
`74594e8f4250680adf590507a306655a299935343583256f3b722c48a1bc1cb0`.
It is absent from the staged boot files and the ZIP source archives. The reduced
bank occurs once in the boot payload and is absent from the numbered components.
No CUP is staged.

The 5% reserve needs an unrounded boot image of 329,405,440 bytes, just
394,240 bytes over the previous 329,011,200-byte geometry boundary. Rounding
adds 32,506,880 bytes. This is the cause, rather than an extra SoundFont copy.

## Decision required

Changing the 5% reserve would amend the media contract. Eliminating the existing
boot/component duplication needs a storage/source-access design: numbered files
are currently required by Control Panel when the installed OS mounts only the
ISO tree. Deleting either replica alone breaks installation or reinstallation.
The largest existing duplicates are the unified DOS image (54,710,272 bytes)
and the Quake III installer (48,907,862 bytes); those duplicates predate this change.

| Option, not implemented | Projected ISO bytes | Projected capacity margin |
| --- | ---: | ---: |
| Reserve 4% instead of 5%; identical payloads and geometry granule | 720,074,752 | 17,205,248 |
| Store the unified DOS image once and preserve both access paths | 698,265,600 | 39,014,400 |
| Store the Quake III installer once and preserve both access paths | 704,067,584 | 33,212,416 |
| Gzip full bank; requires streaming decode and catalogue changes | 735,481,856 | 1,798,144 |

These projections hold the other ISO metadata allocation fixed. They are not
completed-image evidence. Gzip level 9 was measured as 130,905,500 bytes without
writing a compressed payload. Deduplicating only files in the outer ISO tree
could reclaim at most 3,323,904 padded bytes, which is insufficient.

## Host evidence

- `nice -n 19 python3 -B scripts/test/cd_media_tests.py`: exit 0; 19 tests,
  one skipped because this worktree has no canonical build manifest. Synthetic
  media, deterministic rebuilds, completed-ISO rejection and 786 C checks passed.
  The separate staging pass validated the actual canonical payload hashes,
  catalogue, eligibility and required source archives.
- `nice -n 19 python3 -B tests/host/desktop/test_setup_components.py`: exit 1;
  three tests passed. The lifecycle executable printed all its functional PASS
  markers, then LeakSanitizer terminated because sandbox ptrace restrictions
  prevent leak checking. Leak detection was not disabled. This suite needs a
  lead rerun outside the restricted sandbox.
- The staged, block-rounded byte delta exactly reproduces 367,664 sectors from
  the lead's failed canonical build. The capacity check still fails; the
  directive's fit gate remains open.

The full command/result table and inventory are in the worktree's
`build/codex/fx-cdfit-report.md` and `build/codex/fx-cdfit-stage.json`.

## Lead decision implemented (2026-11-16 12:51 CET)

This update supersedes the pending-storage-decision status above. Both approved
duplicates now live once inside `CIUKBOOT.IMG`; their numbered ISO entries
reference the same verified contiguous FAT ranges. Setup's boot-manifest paths
and Control Panel's mounted-ISO source paths remain available. The contract,
integrity checks and primary sources are in
[cd-setup-plan.md §3.5](../design/cd-setup-plan.md).

The 5% reserve, whole-image El Torito geometry and uncompressed optional full GM
bank remain. Normal mkfs FAT alignment makes data CD-addressable; its track
rounding is budgeted in the planner, and formatted capacity must cover the
planned clusters. No runtime or public ABI changes were needed.

- `nice -n 19 python3 -B scripts/test/cd_media_tests.py`: exit 0, 21 tests,
  20 passed and 1 expected missing-canonical-manifest skip. Production media
  model: 807 checks, 0 failures; shared FAT/ISO reads, extraction, corrupt-range
  rejection, deterministic ordinary/native-layout builds and size gates pass.
- `nice -n 19 python3 -B tests/host/desktop/test_setup_components.py`: exit 1,
  4 of 5 tests pass; all C lifecycle checks, including DOS/Q3 remove/add and
  same-size corrupt-source refusal, finish before the sandbox's LeakSanitizer
  ptrace failure. Leak checking stays enabled; lead rerun required.
- Actual canonical staging, stopped before image construction: both outer
  allocations removed (103,618,560 bytes); planned boot extent remains
  361,912,320 bytes. Projected ISO 649,361,408 bytes including current source
  ZIP growth; projected capacity margin 87,918,592 bytes, or 85,821,440 bytes
  after another 2 MiB for metadata growth. This is not a completed-ISO result.

The appended implementation report has exact commands, logs and remaining
integration work. No further size decision is required. Lead still needs a
green component sanitizer run, the canonical build, completed-size/hash evidence
and boot/acceptance validation. No QEMU or canonical image build ran here.
