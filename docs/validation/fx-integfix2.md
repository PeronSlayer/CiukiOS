# Integration host checks: fx-integfix2

The directive fixes host evidence on the integrated source state without
changing runtime behavior or public headers.

## Research and decisions

The directive names no external primary sources. The relevant tool contract
was checked against the [GNU Binutils nm manual](https://sourceware.org/binutils/docs/binutils/nm.html):
`-g` selects external symbols, `--defined-only` selects definitions, and
weak definitions may coexist with strong definitions. The shared audio
namespace helper retains the existing strong-export filter and duplicate
checks. Mandatory own objects fail on an unsuccessful `nm`; unreadable
foreign scratch/unsupported files are skipped and counted in each PASS line.
A skipped file supplies no symbol evidence. Available host/target objects do
not establish a canonical kernel link pass.

The display-name oracle exempts the existing Radeon KMS family directory
and exactly `sdk/gallium/r300.c`, whose subjects are Radeon-specific. Shared
Linux DRM and Gallium frontends remain checked. The non-display audio-owner
line exemption matches the integrated device inventory again.

The healthy acceleration-worker fixture now supplies the chip-aware 3dfx
backend selector at its existing simulated GPU/backend boundary. It asserts
that the seeded chip is Voodoo3 and returns the fixture backend; production
owner attachment, worker, renderer and registry logic remain linked. The
lost-owner fixture also supplies fail-fast allocation/backend hooks for
callbacks retained by ASan; those hooks must remain unreachable during stop.

The native-layout manifest classifies the new license destinations as
`move`/`LICENSES`, following the existing builder entries. New network
register/IOCTL vocabulary, comments and host evidence keys are `reference`;
installer path assertions follow the existing test-infrastructure classification.
Obsolete fingerprints for retired network code, edited installer assertions
and removed DOS self-test vocabulary are removed. Exact fingerprint and
occurrence checks remain enabled; classifications grant no migration authority.

## Verification scope

The named checks are `tests/host/audio/run.sh`,
`tests/host/test_display_driver_names.py`, `tests/host/test_accellost.py` and
`scripts/native_layout_inventory.py --check-classes`. The shared scanner also
has focused regression tests for failed reads, partial output, duplicate
strong definitions, weak/undefined filtering and real object/archive inputs.

Host tests run sequentially at nice level 19. The implementer's sandbox
requires `ASAN_OPTIONS=detect_leaks=0`; ASan/UBSan results exclude leak
qualification. The lead must rerun sanitizer checks with leak detection
outside the sandbox. H1, QEMU and image-build qualification are outside this
implementation run. Exact commands and outcomes are in the implementer's
worktree report at `build/codex/integfix2-report.md`.
