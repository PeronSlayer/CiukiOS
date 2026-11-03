# fx-relbeta: the 1.0 Beta ships as three releases: Games edition, Base edition and VM packages

- **Written:** 2026-11-03 21:22 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-relbeta`, branch `wt/fx-relbeta` from `wt/beta-img16` (`dbc67398e`).

## Owner decision (2026-11-03, 21:11–21:12)

The 1.0 Beta is published as `1.0.0-beta.1`, and only once the lead confirms the beta is ready. That is not part of this directive: it delivers the packaging only, and publishes nothing.

Three releases:

| Release | Contents |
| --- | --- |
| **Games edition** | The complete image with the twenty shareware/demo DOS titles of `tests/dos-titles/games20.json` installed, ready to play from the Games menu, with sound configured. |
| **Base edition** | Today's canonical image (`make build-full`), with the five shareware titles already bundled by `scripts/build_games_disk.py`, and the Setup CD. |
| **VM release** | QEMU, VMware and VirtualBox packages (and the OVA) of the **Base** edition only. |

## Current state

- `scripts/release_stable.py` and `docs/release-process.md` package **one** approved canonical image and Setup CD into a single release that contains:
  - disk, QEMU, VMware and VirtualBox ZIPs;
  - the OVA;
  - the Setup ISO;
  - sources;
  - notices;
  - `SHA256SUMS`;
  - the notes.
- Tags are `v<version>`.
- `config/release-policy.json` holds the approval of one image SHA-256.
- `scripts/build_games_disk.py` builds `CIUKIGAM.IMG` with five titles from `third_party/games/` (pinned `UPSTREAM.json`).
- **The other fifteen titles** are staged only at test time:
  - archives under `third_party/games/*`;
  - pinned installed trees in `games20.json` (`installed.files`);
  - pins in `build/downloads/dos-titles/<id>-installed`, from `dos_calibrate.py` `pin-installed`.

## Scope

### 1. Games edition build

A games-edition image built from the **same** source commit as the base canonical image, as a declared release variant. This is the owner-approved variant: record it in the validation document.

Each of the twenty titles is installed exactly as its calibrated original installation produces it:
- the pinned installed tree, byte-identical to `games20.json` `installed.files`, including the sound configuration that the calibration's setup writes;
- registered in Add/Remove Programs, so it can be uninstalled;
- with its Games menu entry.

The build reads only the pinned vendored archives or the pinned installed trees, never the network. Missing pins refuse the build with the title id.

**Licences.** Each title's licence or distribution terms (`terms_reviewed` in `games20.json`) go into the image's `/system/licenses` and the release's notices ZIP. The owner allows all licences; just carry the notices.

**Limits.** The 512 MiB image size and its FAT32 layout: if the twenty titles need more, propose the smallest change and record it.

The base canonical build, its tests and its hash must not change. Tests never use this variant: the acceptance suite still runs on the base canonical image.

### 2. Release packaging

Extend `release_stable.py` to produce the three releases from one approval record.
- **Approval:** the base image SHA-256 and the games-edition SHA-256, both from the same `source_commit`.
- **Assets:**
  - Base: disk ZIP, Setup ISO, sources, notices, `SHA256SUMS`, notes;
  - Games: disk ZIP, sources, notices including the game terms, `SHA256SUMS`, notes;
  - VM: QEMU, VMware and VirtualBox ZIPs, OVA, sources, notices, `SHA256SUMS`, notes.
- **Tags and titles:** choose them under the existing SemVer rules. For example, three GitHub releases tagged `v1.0.0-beta.1`, `v1.0.0-beta.1-games` and `v1.0.0-beta.1-vm` are not valid SemVer pre-release precedence. So prefer one tag `v1.0.0-beta.1` with three clearly named release asset groups, or explain a better scheme in the doc. The lead will confirm before publication.
- **Keep everything else:** every existing audit (private roots, commercial payloads, public-text PC-model rule, Wine corresponding source), `--dry-run`, and the refusal behaviours.
- **Notes:** `docs/release-notes-1.0-beta.md` covers all three editions, with hardware described generically.

### 3. Documentation

`docs/release-process.md` and `docs/build-and-run.md` get the games-edition build command and the three-release procedure.

### 4. Tests (`nice -n 19`)

- `tests/host/test_release_stable.py` extended: three editions, a mismatched commit, a missing game pin, a games-edition hash not approved, a dry run;
- a host test of the games-edition builder on a small fixture: one title tree in and out, the uninstall registration, the menu entry, the licence notice;
- `tests/host/test_build_image*.py`, or the image builder tests, showing the base image is unchanged.

## Rules

Those of `launch-codex.sh`. No image builds (`make build-full`) and no QEMU: the lead builds both images and runs the dry run. Never call `gh` or publish anything. The report goes to `build/codex/fx-relbeta-report.md`.
