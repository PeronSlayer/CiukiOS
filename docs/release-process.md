# Image releases

Stable releases are separate from the suspended push prereleases. Only the lead
runs `scripts/release_stable.py`, after the owner approves the Base and Games disk SHA-256 values.
The pre-push hook and `main: suspended` policy remain in force.

The first beta ISO is planned for 25 December 2026. Its scope is one Setup
ISO for ordinary BIOS PCs of 1998–2004 and the three VM hosts below, with
VESA and software OpenGL where family acceleration is not qualified.

Publication also requires the hash-bound evidence in
[`config/release-gates.json`](../config/release-gates.json). See
[recording and reporting release gates](validation/fx-isogates.md). The release
tool prints the gate table in both modes; missing or stale required evidence
blocks publication while the dry run continues its existing input audits.

The inventory requires the public build's T1 checks, the manifest and
public-input audit, the host sweep, boot smoke, the complete automated
acceptance including self-test, Setup and the named compatibility suites.
It also requires separate CD boot and install records for QEMU, VirtualBox
and VMware, plus trials on different early and late BIOS PCs. Host records
bind to the source commit; the other records bind to both disk and ISO
SHA-256 values. Changing the gate or suite definition invalidates its old
record. The lead records this evidence before publication.

## Research and implementation contract

The release tool reads the existing `build_image.py` and `build_cd.py` schemas:
their clean-source fields are `git_dirty: false` and `git_revision`, rather than
the portable bundle's `source_dirty` and `source_commit`. Both builds must name
one clean commit; the CD must additionally identify that disk's SHA-256 and
have `source_matches_build: true`. Packaging never rebuilds or scrubs the approved
disk: every converted disk must compare equal to its original logical sectors.

- [QEMU image utility](https://www.qemu.org/docs/master/tools/qemu-img.html)
  and [disk formats](https://www.qemu.org/docs/master/system/images.html):
  use explicit raw input, standalone qcow2, streamOptimized IDE VMDK for OVF,
  and monolithicSparse IDE VMDK for the runnable VMware VMX package. Check
  formats and compare every conversion to the approved raw disk.
- [QEMU invocation](https://www.qemu.org/docs/master/system/invocation.html)
  and [i440fx devices](https://www.qemu.org/docs/master/system/i386/pc.html):
  retain the repository's qemu-t23 machine, Pentium III, 512 MiB, one CPU,
  standard VGA, AC'97 and PS/2, with E1000 user networking and local RTC.
  Launchers prefer the host's KVM/WHPX/HVF accelerator where available, then
  TCG. Apple Silicon needs TCG for this x86 guest. Emulators are installed
  separately; their binaries and firmware are not redistributed.
- [DMTF DSP0243 1.0.0](https://www.dmtf.org/sites/default/files/standards/documents/DSP0243_1.0.0.pdf),
  sections 5, 7, 8 and 9, and the
  [OVF 1.0.0 schema](https://schemas.dmtf.org/ovf/envelope/1/dsp8023_1.0.0.xsd):
  an uncompressed USTAR OVA starts with the OVF descriptor, then its SHA-1
  manifest and referenced streamOptimized disk. Outer `SHA256SUMS` uses SHA-256.
  The descriptor declares one IDE PIIX4 disk, 512 MiB, one CPU, ES1371, E1000
  and VGA. VirtualBox's
  [OVF importer](https://raw.githubusercontent.com/mirror/vbox/master/src/VBox/Main/src-server/ApplianceImplImport.cpp)
  maps the simple OVF sound request to AC'97 and defaults IDE to PIIX4;
  these are upstream source observations, with runtime qualification pending.
  Host tests check the schema rules used by this restricted descriptor
  (namespaces, required attributes/elements, order, types and references), plus
  semantic disk/controller/network links. This is not importer certification.
- [Wine 10.0 LGPL 2.1](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/COPYING.LIB),
  sections 4 and 6, and `third_party/wine/SOURCE-OFFER.txt`: publish the exact
  corresponding sources and notices alongside every binary package, including
  Wine's pinned archive, patches, full build recipes and configuration records.
  Reuse the CD's hash-checked `SOURCES` and `LICENSES` contents. Check the CiukiOS
  source tar.xz against the built Git tree, and pinned/produced archives against
  their configured hashes; a URL-only offer is insufficient.
- [GitHub CLI release create](https://cli.github.com/manual/gh_release_create):
  explicitly target the source commit and upload all artifacts with a notes file;
  stable releases do not use `--prerelease`; alpha/beta/rc stages do. Dry runs never invoke `gh`.

The present Setup CD is El Torito hard-disk emulation, without a hybrid USB
boot layout (`build_cd.py`). Distribute it as a CD ISO and state this limit;
use the raw disk for USB writing. OVF device mappings vary by importer, so a
separate VMware VMX explicitly selects ES1371, E1000, IDE and VMware SVGA.
VirtualBox/VMware imports and Windows/macOS launchers require lead runtime
qualification; host conversions do not establish boot or driver compatibility.

## Procedure

The lead runs `make build-full` from one clean source commit under the caps
in [Build and run](build-and-run.md). That target builds the canonical Base
disk and then the Setup CD; `make cd` invokes the CD recipe separately.
The separate Games variant uses the same source revision and existing Base disk;
see [managed DOS capacity validation](validation/fx-relbeta2.md).
It never replaces the canonical disk, CD, manifests or acceptance input.

```bash
# Lead only, after checking memory; run sequentially with all other heavy jobs:
systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- \
  nice -n 19 python3 scripts/build_games_edition.py
```

All twenty calibrated trees must be present at their `games20.json` installed
paths. Missing files, hashes, sound configuration pins or original licence
notices refuse the variant with the title id. No build downloads media or
runs an installer. Copy the verified pins into this checkout before building;
do not point the builder at private media or substitute extracted archive data.
Base retains its 512 MiB FAT32 outer disk and 128 MiB managed DOS C: layout.
Games rebuilds its private FAT16 C: at 256 MiB using the same recipe, preserving
all Base file bytes and boot code, and reserves at least 32 MiB for saves.
The current managed FAT16/BIOS contract accepts up to 504 MiB. Games measures
allocated Base content and replacement payloads, reserves 64 MiB in the outer
FAT32 volume, and rounds up to 64 MiB units (at least Base's size). The manifest
records the measurements and geometry. Games can therefore exceed 512 MiB.
VM conversions always use the Base disk.

Record the owner's approval under `stable` in `config/release-policy.json`:
`owner_approved: true`, the full `approved_image_sha256` (Base), full
`approved_games_image_sha256` (Games), their shared full `source_commit`, and
`approval_record`. The shipped defaults grant no approval. These are operator
records, not cryptographic signatures. Publication readiness remains a separate
lead/owner decision; this directive grants none.

Three GitHub releases carry one SemVer identity, `1.0.0-beta.1`:

| Release tag | Title | Media |
| --- | --- | --- |
| `v1.0.0-beta.1` | CiukiOS 1.0.0 Beta 1 | Base disk and Setup ISO |
| `v1.0.0-beta.1-games` | CiukiOS 1.0.0 Beta 1 – Games edition | Games disk |
| `v1.0.0-beta.1-vm` | CiukiOS 1.0.0 Beta 1 – Virtual machines | Base VM ZIPs and OVA |

`-games` and `-vm` label editions on Git tags, not separate SemVer versions.
The manifests, package names, sources and running OS retain `1.0.0-beta.1`.
All three releases are GitHub prereleases. Their assets use these prefixes:

| Group prefix | Media | Accompanying assets |
| --- | --- | --- |
| `ciukios-1.0.0-beta.1-base-` | `disk.zip`, `setup.iso` | Sources, notices, notes, checksums, disk/CD manifests |
| `ciukios-1.0.0-beta.1-games-` | `disk.zip` | Sources, notices including all twenty original game terms, notes, checksums, variant manifest |
| `ciukios-1.0.0-beta.1-vm-` | `qemu.zip`, `vmware.zip`, `virtualbox.zip`, `appliance.ova` | Base sources, notices, notes and checksums |

Each prefix has `sources.zip`, `notices.zip`, `NOTES.md`, `TESTERS.md` (the tester
guide, [beta-testers.md](beta-testers.md) at the source commit, byte for byte) and `SHA256SUMS`.
Each release also uploads its own `RELEASE-NOTES.md` and `SHA256SUMS`, prepared
under its `base`, `games` or `vm` subdirectory. The shared sources ZIP has
identical bytes in all three releases; Games adds its original title notices.
The preparation directory also retains common notes and checksums for inspection.
Every edition must be fully prepared and checksum-verified before the first
upload; an existing tag for any edition blocks all publication. Alpha/beta/rc
use GitHub's prerelease flag; the suspended push hook remains unchanged.

Install Python 3, mtools, xorriso, qemu-img, Git and authenticated GitHub CLI.
Keep the configured private roots available for the existing content audit.
Packaging refuses absent approval, mismatched hashes/commits or dirty source,
unlisted FAT/ISO files, private roots or bytes, private payloads
([private-payloads.md](design/private-payloads.md); build the image with
`CIUKI_PRIVATE_PAYLOADS=none`), commercial data, missing component
notices, missing pinned game terms, and incomplete Wine corresponding source.
It audits both disks, nested images, the CD and source archives. It does not
modify or scrub the approved inputs. Converted disks must compare sector-for-sector
with Base. Public generated text must use generic hardware classes; specific PC
models are refused. Channel notes and CHANGELOG text come from the built commit.

```bash
python3 scripts/release_stable.py --version 1.0.0-beta.1 \
  --approved-image-sha256 <base-sha256> \
  --approved-games-image-sha256 <games-sha256> --dry-run
# Only after the lead confirms readiness and publication approval:
python3 scripts/release_stable.py --version 1.0.0-beta.1 \
  --approved-image-sha256 <base-sha256> \
  --approved-games-image-sha256 <games-sha256>
```

### Candidate dry run without the owner (fx-relbeta)

Omit both `--approved-*` hashes for a candidate dry run. It reads no approval
from `config/release-policy.json`, takes the candidate hashes from the build
manifests, runs every audit below and prints the manifest of each artifact
(final SHA-256 of copied files, members of the ZIP/OVA containers); publication
stays refused until the owner approves both hashes. See
[fx-relbeta validation](validation/fx-relbeta.md) for the edition matrix and the
lead's QEMU checklist.

```bash
python3 scripts/release_stable.py --version 1.0.0-beta.1 --dry-run \
  --manifest-out build/codex/relbeta-manifest.json [--with-conversions]
```

The candidate and approved dry runs also check, at the built commit:
`config/release-sources.json` (every `third_party/` import and every local
`build/downloads/` entry is classified; every import compiled into a shipped
binary has its corresponding source in a verified `\SOURCES` archive and its
notices installed byte for byte), the private-data scan of installed bytes
(private keys, the owner's logs, build-host home paths, and the inventory's
private roots such as `build/rskt` and the Win32 workloads), and the tester
guide (install steps for every artifact, minimum hardware and Collect logs).
The audit also checks the ciukios.com report-page reference, manual form
upload instructions and report code, and refuses unresolved destination
placeholders or e-mail addresses in the tester guide. Findings are listed
together and refuse the run after the manifest is printed.
`--with-conversions` also converts the VM disks under `build/codex` and records
their hashes.

Fetch tags before an offline preview. Dry run validates both disks and the CD,
prints all three release identities and conversion/publication commands, and writes no
release outputs or network requests. Exact existing tags are refused locally;
publication checks remote tags too. No GitHub CLI is invoked by the implementer.
The lead checks `sha256sum -c SHA256SUMS` in the prepared release directory and
each release's uploaded checksums. Uploads run sequentially after complete local
preparation. A transport failure can leave a subset published: inspect that
state explicitly; automatic retries and overwriting existing tags are refused.

Packaging stages under `build/codex`, never host tmpfs. A failed preparation
preserves the old release. Success retains only the new directory under
`build/releases/`; unrelated outputs there are refused. Upload failure retains
complete prepared artifacts for inspection. Existing destinations are never
overwritten or automatically retried.

The Setup ISO is an El Torito hard-disk-emulation CD, not a hybrid USB image.
Use the raw disk ZIP with Rufus DD mode, balenaEtcher or dd for whole-disk writing,
which erases its destination. Windows/macOS launchers and VMware/VirtualBox imports
still require lead runtime qualification; host conversions alone do not certify
boot, drivers or game compatibility.

The release packager produces SHA-256 checksums and operator approval records;
it has no signing step for the ISO or ZIPs. CiukiOS update packages (`.CUP`)
use ECDSA P-256 signatures over a SHA-256 manifest digest, checked by the
kernel with BearSSL. The [update contract](design/ciukios-update.md) describes
that package format and verification path.

Host verification (one suite at a time):

```bash
nice -n 19 python3 -m unittest discover -s tests/host -p 'test_games_edition.py' -v
nice -n 19 python3 -m unittest discover -s tests/host -p 'test_release_stable.py' -v
nice -n 19 python3 -m unittest discover -s tests/host -p 'test_release_beta.py' -v
nice -n 19 python3 -m unittest discover -s tests/host -p 'test_image_*.py' -v
```

## Semantic version identity

[SemVer 2.0.0](https://semver.org/spec/v2.0.0.html) sections 9–11 define
pre-release identifiers, build metadata and precedence. CiukiOS uses its official
regular expression, restricts release stages to `alpha.N`, `beta.N`, `rc.N`
(N >= 1), and keeps metadata out of release tags. `config/version.json` stores
only the full release version; stage and human name are derived. The native API
in `docs/developer-api.md` and on-disk formats define the public compatibility
boundary; breaking either after 1.0.0 requires a new MAJOR.

Pass the full version to `--version`; there is no `--channel`. A Base tag is `v<version>`; Games and VM append their edition labels. GitHub prerelease is true exactly when a pre-release part exists.
The same image-bound owner approval is mandatory for every channel. RC notes
come from `docs/release-notes-1.0-rc.md`; alpha/beta notes keep their existing
filenames. Metadata is `+build.<build id>.g<short commit>` and never affects
ordering. Offline previews check local tags; publication also checks remote
refs and refuses a reused version instead of incrementing a counter.
