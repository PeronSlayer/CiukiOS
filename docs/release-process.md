# Image releases

Stable releases are separate from the suspended push prereleases. Only the lead
runs `scripts/release_stable.py`, after the owner approves the Base and Games disk SHA-256 values.
The pre-push hook and `main: suspended` policy remain in force.

The first beta ISO, 1.0.0-beta.1, came out on 25 December 2026. Its scope
is one Setup ISO for ordinary BIOS PCs of 1998–2004 and the three VM hosts
below, with VESA and software OpenGL where no family driver starts on the
card.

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

Carried evidence (owner decision 2026-12-25, 1.0.0-beta.1). A PASS of a QEMU
suite or host suite gate may stand for a later release identity only through
a carry record that names the owner's approval:
`python3 scripts/release_gates.py carry --gate <id> --disk-sha256 … --iso-sha256 …
--source-commit … --from-disk-sha256 … --from-iso-sha256 … --from-source-commit …
--approval "<decision>" --by lead`. The report counts the carry only when the
candidate has no record of that gate (any record of the candidate, even a FAIL,
wins). The gate definition must be unchanged, and the source identity's own
row must be PASS. The carried row names its source and approval. Carries never
chain. Image checks, the CD VM gates and physical trials always run on the
candidate. A carried host sweep also satisfies the runner's host-test
prerequisite (`run.py` evidence `carried host-sweep record`).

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
  retain the packaged i440FX virtual PC with one Pentium III CPU, 512 MiB,
  standard VGA, AC'97 and PS/2, with E1000 user networking and local RTC.
  Launchers prefer the host's KVM/WHPX/HVF accelerator where available, then
  TCG. Apple Silicon needs TCG for this x86 guest. Emulators are installed
  separately; their binaries and firmware are not redistributed.
- Every VM package selects the devices of the qualified machines in
  [`iso-vm-configurations.md`](validation/iso-vm-configurations.md) ("Exact
  hardware" and "Release VM packages", fx-vmpack): the VMware VMX is rendered
  from the qualified `scripts/vm/ciukios-vmware.vmx.in` with only the
  `VMX_PACKAGE` keys changed; the VirtualBox scripts run the options of
  `scripts/vm/ciukios-virtualbox.sh` (VBoxManage 7.1 names: VMSVGA, 82540EM,
  AC'97 with STAC9700); the QEMU launcher is that document's QEMU column.
  Host tests compare the generated packages with the document's cells.
- [DMTF DSP0243 1.0.0](https://www.dmtf.org/sites/default/files/standards/documents/DSP0243_1.0.0.pdf),
  sections 5, 7, 8 and 9, and the
  [OVF 1.0.0 schema](https://schemas.dmtf.org/ovf/envelope/1/dsp8023_1.0.0.xsd):
  an uncompressed USTAR OVA starts with the OVF descriptor, then its SHA-1
  manifest and referenced streamOptimized disk. Outer `SHA256SUMS` uses SHA-256.
  The descriptor declares `VirtualSystemType` `vmx-10`, one CPU, 512 MiB, two
  PIIX4 IDE controllers (one per channel) with the disk on the primary master
  and an empty CD on the secondary master, E1000 on NAT, a sound card
  (`ensoniq1371`) and a display. Section 8.2 makes `ovf:required` default to
  TRUE and fails unknown Items, so the CD, sound and display Items carry
  `ovf:required="false"`. VirtualBox 7.1's
  [OVF reader](https://github.com/VirtualBox/virtualbox/blob/v7.1.18/src/VBox/Main/xml/ovfreader.cpp)
  has no display (ResourceType 24) case and fails such an Item when it is
  required; its
  [importer](https://github.com/VirtualBox/virtualbox/blob/v7.1.18/src/VBox/Main/src-server/ApplianceImplImport.cpp)
  maps any sound card to AC'97 (codec STAC9700, audio output off), E1000 to the
  82545EM unless the system type names VirtualBox, IDE to PIIX4, attaches no
  optical drive in the generic path and leaves VBoxVGA with 4 MiB. These are
  upstream source observations, with runtime qualification pending; the
  VirtualBox ZIP, not the OVA, is the explicit VirtualBox configuration.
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
use the raw disk for USB writing. OVF device mappings vary by importer, so the
VMware VMX and the VirtualBox scripts select the qualified devices explicitly.
VirtualBox/VMware imports and Windows/macOS launchers require lead runtime
qualification; host conversions do not establish boot or driver compatibility.

## Procedure

### Source closure and signing

[GPLv2 section 3](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
requires the corresponding modules, interfaces and compilation/installation
scripts. The same text was checked in the
[Linux v6.12 upstream licence](https://raw.githubusercontent.com/torvalds/linux/v6.12/LICENSES/preferred/GPL-2.0).
[GPLv3 section 1](https://www.gnu.org/licenses/gpl-3.0.en.html), also checked in
[GCC 14.2's upstream licence](https://raw.githubusercontent.com/gcc-mirror/gcc/releases/gcc-14.2.0/COPYING3),
includes the scripts controlling generation, installation and execution.
The GNU website was unavailable during this implementation's research; the
upstream copies supplied the licence text. The source package retains whole
tracked `tests/`, `assets/` and public vendor frontiers, including original
conversion inputs, generators, their data
and notices. This preserves the preferred modification sources even when a
checked-in generated header lets the canonical build skip its generator.
Explicit build-reference documents supplement these frontiers. Pinned upstream
archives and offline reconstruction records complete the source package.

`scripts/release_rebuild_check.py` is the blocking corresponding-source check.
It rebuilds from the actual CD source archives in an empty directory outside
the checkout. Bubblewrap exposes only system tools, the documented compiler
installation and this extracted tree, with a separate network namespace and
no developer tree, release artifacts or existing build caches mounted inside.
The host compares the original and rebuilt disk files, Setup boot files and
ISO files by SHA-256. Every difference blocks, including a timestamp-only
difference. Missing build inputs include the failing command and diagnostic
path in the evidence. A failed isolation setup never falls back to a normal
build. A successful report is bound to the exact disk and ISO hashes and is
required for publication; dry runs record missing or failed rebuild evidence.

This implements the compilation-script obligations above by exercising the
recipient's build, rather than treating static Python analysis as a proof.
The [SOURCE_DATE_EPOCH specification](https://reproducible-builds.org/specs/source-date-epoch/)
defines the reproducible UTC build timestamp used for this rebuild. The
[Bubblewrap manual](https://github.com/containers/bubblewrap/blob/main/bwrap.xml)
documents the empty mount namespace and network isolation used by the check.
These are build-host requirements, not additions to the installed system.

`scripts/source_closure.py` is an independent advisory static audit, not the authority
for narrowing those frontiers or proof of a complete rebuild. It follows known
canonical Make targets, Python path expressions, function-scoped aliases,
literal loops, file globs, directory consumers, local imports, referenced shell
recipes and JSON catalogues. Explicit conversion entry points include the
splash photograph, exact approved portrait, Tango archive and upstream fonts.
Other generators and their preferred inputs remain packaged through the
whole-directory frontiers. The check never executes a recipe. It uses tracked
filenames and current recipe bytes for CD creation, and Git blobs from the
built commit for release verification. Findings are retained in release
evidence but do not by themselves reject a CD or release. Archive hashes,
private-source exclusions and archive member verification remain blocking.
Requirements do not come from `source_tree.include`, `cd-components` or the
release inventory itself.

Shell/Make paths rooted at `$TASK_ROOT`, `${TASK_ROOT}`, `$ROOT`, `${ROOT}`
or `$(ROOT)` are interpreted relative to the repository, so the canonical
`scripts/build_sdk.sh` wrapper leads to `sdk/build_sdk.py`. Literal JSON
subscripts, aliases and zero-argument pin helpers resolve filenames from
referenced catalogues through the same revision reader. For example,
FreeType's `record["archive"]` resolves from `config/sdk-pins.json`;
removing `FTYPE.TXZ` from the packaging configuration produces an archive
finding independently of any literal Makefile path. Packaging inventories
cannot supply these values.

NASM `%include` dependencies are followed recursively, including cycles,
relative to the including file, the repository build working directory and
the conservative union of `-I`/`-i` paths derived from build commands. This
follows NASM's [include search options](https://www.nasm.us/doc/nasm02.html#section-2.1.18)
and [include directive](https://www.nasm.us/doc/nasm05.html#section-5.9.1).
Generated includes have no tracked member to package; their generating recipe
remains required. The real `ciukldr.asm` → `disk.inc` → `convert.inc` chain
and `memory.inc` are regression fixtures independent of broad `src/` inclusion.
As with Python paths, macro-generated include names need explicit scanner
coverage when introduced; this is a conservative static check.

A directory assigned to a variable is only an audit anchor. Its uses,
`glob` and `rglob` supply tracked members, including repository-root patterns
and files at the top level of a recursive glob. Positional patterns and
`pattern=` keywords use the same evaluation. A helper consuming a directory retains all its possible
members. Literal reads require exact filenames, including any `*`, `?` or
square brackets; only explicit glob helpers interpret filename patterns,
consistent with [Python's Path.open and Path.glob](https://docs.python.org/3.11/library/pathlib.html#pathlib.Path.open).
Unknown computed path fragments retain a separate internal marker and
conservatively enumerate matching tracked files, escaping literal fragments.
This approximation cannot establish which computed filename a recipe will use.
Finite tuple rows and repeated loop variables retain their correlations,
including rows containing Path expressions rather than only string literals.
Loop-target bindings enter the same reaching-definition analysis as body
assignments. Each iteration resets its targets; subsequent assignments can
replace their bindings or add alternatives before a consumer.
A later straight-line reassignment in the same statement suite replaces its
earlier value. Assignments in other conditional arms, exception handlers or
possibly empty loops cannot do so. The audit conservatively retains possible
definitions across these suites and loop iterations, following
[Python's compound statement rules](https://docs.python.org/3.11/reference/compound_stmts.html).
C/C++ includes follow tracked compiler search paths and including-file directories.
Python imports follow local modules, package initializers, `from package
import module`, relative imports and literal `sys.path` additions, consistent
with the [Python import statement](https://docs.python.org/3.11/reference/simple_stmts.html#import).

The audit reports each unresolved alternative in source reads and helper
arguments with repository path provenance. Positional and keyword containers
use the same recursive path extraction through aliases, nested elements and
branch assignments. Unsupported path transformations and empty or unknown
explicit-read bindings produce expression findings instead of disappearing
from the check. Ordinary helper data and decoded file contents do not become
paths merely because they are passed to a function. Explicit `open`, `read_bytes`
and `read_text` paths, helper arguments with path provenance and glob patterns
are checked relative to the repository. Bare helper strings also retain the
checks under `tests/`, `assets/` and `third_party/`. Known
in-recipe generated outputs, output-only open modes, absolute host paths,
private/data-only roots, repository Git metadata and `build/` outputs are
outside that source-read check. Archive member names and diagnostic messages are not filesystem inputs.
One existing alternative cannot excuse another missing input. Packaging a
whole directory also cannot excuse a missing literal file that a recipe reads.
An unresolved expression may describe generated data or a host-only input
whose provenance the static analysis cannot prove. It remains a finding until
the construction is modeled and covered by fixtures.

This audit does not interpret arbitrary Python, resolve unknown external
search paths or establish that every generator is reachable. New
path-construction idioms need scanner fixtures and review. Release verifiers
and the scanner are packaged as tools; their audit universes are not build
inputs. Existing pinned/produced archive, imported source, notice, installed
byte and private-payload audits still apply. Data-only imports remain governed
by those media audits. The canonical image's game package records and licence
texts are included in CIUKIOS.TXZ. Original game archives are declared rebuild
prerequisites, preserving the original game-member and DMFAQ exclusions.

`source_tree.deduplicate_pinned` replaces byte-identical files already carried
in a pinned archive on the same CD with references in
`ciukios/config/source-archive-references.json` inside CIUKIOS.TXZ. Each reference
records the CD archive, its pinned SHA-256, the exact member, source SHA-256,
size and Git executable mode. Patches and changed files stay in CIUKIOS.TXZ.
The CD producer compares working-tree bytes; release verification independently
compares the built Git blobs and the pinned archives extracted from the ISO.
A file stored both directly and by reference, a missing member or a changed
reference manifest fails archive verification.

After extracting CIUKIOS.TXZ, restore the referenced inputs offline before
building, using a host with Python 3.11 or later:

```bash
python3 ciukios/scripts/source_archive.py --restore ciukios --sources /path/to/CD/SOURCES
```

The restore command checks archive and source hashes, restores executable
modes, refuses changed destination files and symlink destinations, and never
extracts upstream paths onto the host filesystem.

Generated source archives use a single solid xz stream, preset 9 extreme,
a 64 MiB dictionary and path-sorted tar members with fixed modes, owners and
timestamps. The same writer serves the system and unified DOS source archives.
Pinned upstream archives retain their original bytes. The
[upstream xz manual](https://tukaani.org/xz/man/xz.1.html) documents approximately
65 MiB decoder memory at this preset, within the release audit's existing
128 MiB xz decoder cap. Suffix sorting and preset 6 produced larger system
source archives in the size comparison. Compression settings alone do not
establish native extraction support; that requires an actual decoder test.

The CD limit remains 360,000 sectors of 2,048 bytes. A source-size projection
must start from the last successful CD manifest, subtract the old rounded
source extents and add the new rounded extents, including newly required
archives. Include changes to the rounded boot-image extent and subtract loose
ISO extents that now share verified boot-file storage. Account separately for
manifest growth. At least 7,200 sectors of headroom is the qualification target.
If the complete closure cannot meet that target, retain every source
obligation and report the deficit before producing a hardware image.

The Setup boot volume is immutable. Its planner reserves no runtime allocation
space: it counts file and directory allocations, enforces the FAT32 minimum,
and selects the smallest cylinder/CD-aligned image that fits after formatter
alignment. Setup writes installation records to the destination; Rescue writes
reports and publication temporaries to a writable USB FAT volume. Disk logs and
swap are disabled on a Setup boot. The evidence and primary specifications are
in [the CD storage contract](design/cd-setup-plan.md#read-only-boot-volume-sizing-and-additional-aliases).
The generated manifest records the computed padding and actual formatted
capacity; undersized FAT32 volumes fail even when their payload would fit.

Every nonempty loose ISO file matching a boot file by size and SHA-256 shares
its verified contiguous FAT extent. This includes component files, the component
catalogue and loose licence texts, with their original names and contents.
The byte checks and extraction checks apply to every alias. Pinned upstream
archives retain their internal notices and original hashes; compressed archive
members cannot be replaced with raw ISO extents. The CD manifest has its own
contents, including the alias records, so it remains separately stored.

Downloaded archive paths discovered in recipes and their pin catalogues are
reported against configured pinned sources and existing data/reference/host-tool
dispositions. The rebuild establishes whether the packaged inputs suffice;
inferred requirements alone do not block release. Component-declared archives
still require actual bytes and verified pins. This exposed the omitted Lua test-suite input: `LUA548T.TGZ`
now carries the pinned `lua-5.4.8-tests.tar.gz`. Lua's
[upstream test-suite page](https://www.lua.org/tests/) publishes the matching
SHA-256 and explicitly applies its [MIT licence](https://www.lua.org/license.html)
to the suite. Kenney's download cache is the same archive already vendored
under `assets/sounds/kenney-interface/`; the pending MinGW archive in the
toolchain research record is not a selected input. These dispositions do not
remove any existing source or notice obligation.

Run the advisory reports before building, and on the final integrated commit:

```bash
nice -n 19 python3 scripts/source_closure.py
nice -n 19 python3 scripts/source_closure.py --commit HEAD
nice -n 19 python3 scripts/build_games_edition.py --check-inputs
```

After the canonical build, create an empty parent on a disk filesystem outside
the checkout, then run the blocking rebuild sequentially under the build cap:

```bash
mkdir -p ../CiukiOS-release-rebuild
systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- \
  nice -n 19 python3 scripts/release_rebuild_check.py \
  --image /path/to/ciukios.img --iso /path/to/ciukios-setup.iso \
  --prerequisites /path/to/prerequisites \
  --work-parent ../CiukiOS-release-rebuild \
  --report build/codex/release-rebuild.json
```

The child runs `make --no-print-directory -j1 CAP= build-full`, the same image,
application, module and CD targets as the canonical build. `CAP=` suppresses
nested scopes inside the already capped, isolated process. Temporary extraction
and build outputs are removed on exit; the report and adjacent `.log` remain.
The check never imports existing `build/` files into that tree. Missing inputs
must be supplied by correcting the source package or its documented recipe,
then rebuilding and checking a new canonical artifact pair.

Before that target, the child runs
`bash tests/host/dos/run_unified_file.sh` without cached-artifact arguments.
This documented recipe builds and qualifies the DOS kernel, driver and both
shell languages from source. Its generated qualification record and binaries
are checked with `unified_dos.fork_guest_files()` before image construction.
The initial `build/` may contain only the new source index, SHA-256-verified
pinned archives restored from the CD, and verified toolchain prerequisite
downloads. Existing qualification records, tools or other cache files are
rejected. `config/toolchain-prerequisites.json` is the single list of imported
downloads; it references the authoritative compiler records in
`config/openwatcom.json` and `config/openwatcom-v2.json` and the original
shareware/demo archives in `config/game-prerequisites.json`. Game archive pins
must also match their packaged UPSTREAM.json records. A recipient obtains
these eight archives from the listed public release mirrors before starting
the offline check. They are not added to the CD sources.
`--prerequisites DIR` imports only regular files at their declared relative
paths, including the `build/downloads/` and `third_party/games/` prefixes. Every declared file must be
present. Undeclared files, directories, links, wrong sizes and wrong hashes
are refused before staging. Copied bytes are checked again. The supplied
directory is never mounted in the build namespace. Without these inputs the
check names each missing path and the qualification step. It never uses the
developer's download cache or the network. The
[upstream Open Watcom release](https://github.com/open-watcom/open-watcom-1.9/releases/tag/ow1.9)
documents the two toolchain assets; the package's SHA-256 pins are authoritative.

| Prerequisite path within DIR | Bytes | SHA-256 | Upstream |
| --- | ---: | --- | --- |
| `build/downloads/openwatcom/open-watcom-c-linux-1.9` | 83959748 | `f7484be27eb70028010303fc16bb2acc5a785679567a568b940c28190ddbf3f3` | [Linux installer](https://github.com/open-watcom/open-watcom-1.9/releases/download/ow1.9/open-watcom-c-linux-1.9) |
| `build/downloads/openwatcom/open_watcom_1.9.0-src.tar.bz2` | 27927922 | `6d303327988ee2dda60cfabebf3f45a9758aee4da117d41cf3153fccb7e5e4bf` | [Source release](https://github.com/open-watcom/open-watcom-1.9/releases/download/ow1.9/open-watcom-1.9.0-src.tar.bz2) |
| `build/downloads/openwatcom/ow-snapshot_2026_06_01.tar.xz` | 148913896 | `551c4c8bd7365858da2b9969e30c42d06421a637f25f85c1f2f58beb14e7588d` | [Open Watcom 2.0 snapshot](https://github.com/open-watcom/open-watcom-v2/releases/download/2026-06-01-Build/ow-snapshot.tar.xz) |
| `third_party/games/wolf3d-shareware/1wolf14.zip` | 856401 | `cb2a2ef7ecef14152c65ff93cc3b84fbd3e8eb0c5c1de41a6fc8cdef559451a8` | [Apogee release mirror](https://www.gamers.org/pub/mirrors/ftp.3drealms.com/share/1wolf14.zip) |
| `third_party/games/doom-shareware/doom19s.zip` | 2450688 | `cacf0142b31ca1af00796b4a0339e07992ac5f21bc3f81e7532fe1b5e1b486e6` | [id Software release mirror](https://mirrors.lug.mtu.edu/idgames/idstuff/doom/doom19s.zip) |
| `third_party/games/quake-shareware/quake106.zip` | 9094045 | `ec6c9d34b1ae0252ac0066045b6611a7919c2a0d78a3a66d9387a8f597553239` | [id Software release mirror](https://mirrors.lug.mtu.edu/idgames/idstuff/quake/quake106.zip) |
| `third_party/games/war2-demo/war2demo.exe` | 11235087 | `f837a7d4ffa8e24c9d20abc5656f3f336a1ad2214dd62209e567ef91e6028131` | [Blizzard demo release mirror](https://www.classicdosgames.com/files/games/blizzard/war2demo.exe) |
| `third_party/games/duke3d-shareware/3dduke13.zip` | 5924374 | `c67efd179022bc6d9bde54f404c707cbcbdc15423c20be72e277bc2bdddf3d0e` | [Apogee release mirror](https://www.gamers.org/pub/mirrors/ftp.3drealms.com/share/3dduke13.zip) |

`SOURCES/README.TXT` on the CD is generated from that list and carries these
paths, URLs, sizes, hashes and the rebuild command. Install the system tools
listed in [Build and run](build-and-run.md#dependencies-linux-host) separately.
The offline rebuild installs the verified Open Watcom 2.0 snapshot into its
own empty build directory. It does not mount host `/opt/watcom`. Ordinary
builds use `/opt/watcom`, or `CIUKI_WATCOM_ROOT` when explicitly set, and verify
its compiler version and the SHA-256 and size of the compiler, linker, headers,
DOS libraries and DOS/4GW before compiling. The pinned version is
`2.0 beta Jun 1 2026 05:47:06 (64-bit)`. The release tag is
[2026-06-01-Build](https://github.com/open-watcom/open-watcom-v2/releases/tag/2026-06-01-Build),
commit `ec15f83f62ac025b0be76d34d608f18a6c59da20`.
No other downloaded build-only archive was identified in the canonical recipes.
MinGW and NSIS remain outside the canonical rebuild inputs.

Compiler classification does not cover compiler runtimes redistributed with
applications. The CD always includes `OW19RT.TXZ` for COMMAND.COM and
DOSFSCK.EXE, and `OW20RT.TXZ` for DPMI4GW.EXE. The source subset recipe checks
the upstream archive size and SHA-256, preserves complete `bld/clib` and
`bld/lib_misc` trees, their headers and build support, the original licence,
and the DOS/4GW documentation. The 2.0 subset excludes `build/external`,
which holds Windows Help compiler installers unused by the DOS runtime build.
Each subset includes `RUNTIME.json` with the
source provenance, library mapping and member hashes. Its bytes, fixed epoch,
size and SHA-256 are pinned; the offline rebuild restores that exact subset
from the CD without needing the full 2.0 compiler source download.

The 1.9 source archive is listed above. The 2.0 source is
[2026-06-01-Build.tar.gz](https://github.com/open-watcom/open-watcom-v2/archive/refs/tags/2026-06-01-Build.tar.gz),
66939162 bytes, SHA-256
`f876034fae915bcaacce0a4c4d06cd73b4ac91c644127faa416ede9518f56569`.
It is needed to generate the initial subset, not imported as a recipient
prerequisite. `config/openwatcom-runtime.json` records each library's source
roots and the shared build support. Wlink's library tables establish the
linked set: 1.9 `lib286/dos/clibs.lib` for the shell and
`lib386/dos/clib3r.lib` for the checker, and 2.0 `lib386/dos/clib3r.lib`
for the DPMI client. The build rejects any foreign or unmapped library.
If a future link adds mathlib or another runtime, its source mapping and
archive pin must be extended before that build can pass. CauseWay's complete
sources and notices remain in `UNIDOS.TXZ`.

Runtime sources are checked by compiling the mapped libraries from the shipped
subsets, using the [upstream make architecture](https://open-watcom.github.io/open-watcom-v2-wikidocs/devguide.html).
The support closure includes `bld/comp_cfg` from the runtime include paths,
`bld/d16api` for the DOS32 `hook387.c` headers, and `bld/wmake`, `bld/builder`
and `bld/pmake` for `build.sh preboot`. The 1.9 build also needs `bat/makeinit`
and `bat/makecomm`. Full support trees retain conditional inputs beyond the
measured DOS targets. No upstream source is modified.

Extract each runtime source archive to its own directory, or use this recipe
from the restored CiukiOS source tree. Output directories must not exist:

```bash
nice -n 19 python3 scripts/rebuild_openwatcom_runtime.py \
  --version 1.9 --archive /path/to/CD/SOURCES/OW19RT.TXZ \
  --compiler /path/to/verified/openwatcom-v2 --output build/runtime-check-19
nice -n 19 python3 scripts/rebuild_openwatcom_runtime.py \
  --version 2.0 --archive /path/to/CD/SOURCES/OW20RT.TXZ \
  --compiler /path/to/verified/openwatcom-v2 --output build/runtime-check-20
```

The recipe copies only pinned compiler, assembler, librarian and make
executables. It exposes no prebuilt Watcom headers or libraries. GCC builds
the source generators; the 2.0 subset also bootstraps wmake and builder with
its original script. The runtime makefiles generate DOS headers and aliases.
The final makefile's expanded `libs` variable selects every component to
compile before merging. Wmake's `__MAKEFILES__` and OMF dependency records
record the actual makefile, source and include closure in `evidence.json`.
The test removes `dos16.h` and requires the actual compiler to fail.

Both source versions can be rebuilt with the pinned 2.0 Linux compiler tools
on a 64-bit host. For 1.9, command-line overrides replace bootstrap assembler
and librarian names, remove the obsolete assembler error-file flag, and
disable the newer compiler's warnings 303 and 309. ABI, optimization and CPU
flags remain those of the source makefiles. This is a source-completeness
test; it does not assert equality with the 1.9 release's prebuilt libraries.
The unified DOS source writer also verifies the original FreeDOS outer
packages when producing its source bundle. Its component therefore requires
the existing pinned `FDKERNEL.ZIP`, `FDCOM.ZIP` and `FDSHARE.ZIP` archives on
the CD even when the reference image is absent; the offline rebuild must
not rely on ignored developer copies of these inputs.
The checker's DOS-hosted compiler fallback shares the native option list,
including its port definition and map output. It passes options through the
[documented WCL386 environment variable](https://open-watcom.github.io/open-watcom-v2-wikidocs/ctools.html),
using `#` for `=` in DOS SET commands, to keep each command below the DOS
command tail limit.

The CD `LICENSES` directory includes the Open Watcom licence and
[DOS/4GW redistribution terms](licenses/DOS4GW-REDISTRIBUTION.txt).
The exact grant was located in the pinned 1.9 source's
`OW19/docs/doc/gs/redist.gml` and the matching 2.0 source's
`docs/doc/gs/redist.gml`. It identifies DOS4GW.EXE and grants redistribution
with applications subject to its conditions, including retained notices and
indemnification. [Credits](credits.md#tools) preserves the attributed text.

The kernel uses `SOURCE_DATE_EPOCH`, or the source commit time when it is absent,
and exports it to child tools. Kernel compiler paths are mapped relative to the
source root. For an archive-only rebuild, the check passes the original source
revision and build number from the CD manifest as `CIUKI_REBUILD_REVISION` and
`CIUKI_REBUILD_NUMBER`. A fresh Git index enumerates the restored source files;
no developer history is copied and no substitute history is committed.
Image file and directory timestamps use the build epoch in UTC, including
wallpapers. [Mtools' copy implementation](https://raw.githubusercontent.com/vapier/mtools/main/mcopy.c)
preserves source modification times with `-m`, bypassing its normal clock;
image population therefore uses ordinary copies for every payload.
[Mtools' clock implementation](https://raw.githubusercontent.com/vapier/mtools/main/misc.c)
reads `SOURCE_DATE_EPOCH`. This avoids changing source mtimes and gives both
checkout and extracted-source builds the same FAT timestamp policy.
Other timestamp formats, upstream path embedding and ordering may still yield
`other` differences. Classification is diagnostic and never ignores bytes.

The Games input command is a read-only preflight of all twenty Games installations,
listing missing/changed pinned paths and unavailable original notices; it
downloads nothing and builds no image. A missing Games build is reported
explicitly. A candidate may preview `--edition base --edition vm` (or any
individual edition). Publication still requires Base, Games and VM together;
an edition that cannot be assembled from public inputs requires an owner
decision through the lead, not a policy change in the packager.

Original Games notices can also come from the pinned archives in
`build/downloads/dos-titles/`, the cache populated by
`scripts/test/dos_games.py fetch`. Preflight and notice staging share archive
lookup and enforce the same SHA-256, pinned size and refusal of symlinks in any
path component.
Standalone installed/provenance notices use the same `checked_file()` path
guard in preflight and staging, before hashing. Missing or changed regular
files can fall back to an archive; a linked or escaped candidate is refused
even if its bytes match a notice pin or a valid archive is also available.
Existing package/provenance archive locations retain priority; the cache is
the final candidate. Notice extraction still checks the exact original member
hash, and release auditing checks that notice on the Games disk against the
built revision's catalogue. Run preflight on the integration tree with a real
download directory: lane worktree cache symlinks are deliberately refused.

`config/release-signing.json` selects the owner's full OpenPGP fingerprint:
`3ED811E6B0F7A9A8629F05F95228562F1CA9E303`. Its `keyring_directory` setting
defaults to `legacy/local/release-signing/gnupg`, relative to the repository
root; an absolute path is also accepted. This local-only directory and its
private keys must never be copied into an artifact or committed. Only the
configuration path and fingerprint belong in source control. The lead supplies
the public key separately. Both signing and verification explicitly pass
`--homedir`, overriding ambient `GNUPGHOME` and the user's default keyring.
The dry run resolves the configured path without inspecting the directory.

Release preparation checks the configured signing fingerprint and the
[hash-bound gate inventory](validation/fx-isogates.md) before remote tag
queries or packaging. A missing fingerprint or a required gate without a
current PASS blocks publication. The gate inventory and suite definitions
come from the packaged source commit. A dry run continues through source,
notice, private-payload and edition audits even with blocked gates or no
signing fingerprint. Its artifact manifest records `release_gates` (including
the disk, ISO and source identities), `signing` configuration and planned
`signature_steps`; gate readiness does not grant owner approval. Actual
signing and explicit detached verification still use the
[GnuPG commands](https://www.gnupg.org/documentation/manuals/gnupg/Operational-GPG-Commands.html)
described below. The corresponding-source requirements and archive audit
remain mandatory for every edition.

Source closure treats the configured signing home as private even when it is
under an otherwise included directory such as `assets/`. It refuses tracked
files beneath that home, including files omitted from the source selection.
Both the built revision's configuration and the active signing configuration
are checked. Relative paths and absolute paths inside the repository are
normalized lexically; no signing directory is opened to derive these roots.

Every source archive, including nested archives, retains a mandatory key
audit. GnuPG `private-keys-v1.d/*.key`, legacy `secring.gpg`, complete armor
header lines for private-key blocks, `.gnupg`, the default release keyring
and the configured keyring paths are refused regardless of public-content
hash exemptions. External configured homes are also matched by their full
path if copied into an archive. This guard checks member and link-target
paths. Source-code strings mentioning a header and public-key exports remain
permitted; the installed-byte owner-log and host-path checks remain separate.
Binary secret-key and secret-subkey packets (tags 5 and 7) at the start of
files are also refused, including members at every archive nesting level.
The reader walks the complete framed packet stream: a GNU dummy primary key
or smartcard stub contains no secret material but cannot hide a later real
secret subkey. Framed packets resume at their declared boundary after body
inspection. This follows the packet framing and key fields in
[RFC 9580 sections 4.2 and 5.5](https://www.rfc-editor.org/rfc/rfc9580.html),
GnuPG's [GNU S2K extension parser](https://raw.githubusercontent.com/gpg/gnupg/master/g10/parse-packet.c)
and its [secret-subkey export documentation](https://www.gnupg.org/documentation/manuals/gnupg/Operational-GPG-Commands.html).
The guard follows key-export packet streams, including a public primary key
before a secret subkey, using old and new length encodings; it never searches
arbitrary binary offsets for packet bytes. A tag alone does not classify raster
data as a key: the complete header must fit the file, and the body must contain
version 4 or 6, a four-octet creation time, an RFC-defined public-key algorithm,
its public fields and consistently sized secret fields. Plaintext MPI counts,
bit lengths and checksums, version 6 counts, and encrypted S2K/IV/trailer
framing are checked. This is structural recognition, without decrypting keys
or testing the cryptographic validity of their parameters. All unsigned
four-octet creation times are valid; no host-clock cutoff is imposed. This follows
[RFC 9580 packet framing and key types](https://www.rfc-editor.org/rfc/rfc9580.html#section-4.2).
GnuPG documents the binary fixture operation in
[secret-key export](https://gnupg.org/documentation/manuals/gnupg/Operational-GPG-Commands.html).
Tests generate a disposable key when GnuPG and its agent socket are available;
synthetic old/new packet fixtures always run. Private-key directories
themselves, including empty `private-keys-v1.d` directories, are refused too.
Unknown non-critical packets (types 40–63) are skipped at their declared
boundaries, including partial body lengths, so extensions cannot conceal a
later secret subkey. Unknown critical packets and malformed lengths in an
identified key stream are refused, following
[RFC 9580 section 4.3](https://www.rfc-editor.org/rfc/rfc9580.html#section-4.3).
Legacy headers can encode only critical types 0–15; tests cover both key
header formats around modern non-critical extensions. Public-key fields or
a valid marker identify the stream before malformed framing becomes a
refusal; a raster prefix resembling a key tag is still insufficient.
Partial body lengths on any identified key packet (types 5, 6, 7 and 14)
are refused immediately, including a first packet identified by its public
fields, following
[RFC 9580 section 4.2.1.4](https://www.rfc-editor.org/rfc/rfc9580.html#section-4.2.1.4).
Tests cover a 512-byte partial chunk followed by a definite remainder,
old/new primary headers and every supported wrapper. Legacy indeterminate
lengths remain readable as allowed by RFC 9580 section 4.2.2; they are a
different framing from modern partial lengths.

Source-content exceptions are confined to the reviewed public test-fixture
allowlist, `config/release-public-test-keys.json`. Upstream rows pin the immediate
upstream container's exact SHA-256, its case-sensitive member path and that
member's exact SHA-256, with a project/version/file provenance note. An ordinary
public-content hash exemption cannot allow a key. The release audit reads the
allowlist from the built Git revision, so a newer local edit grants no exception.
This exception applies only
to source members; it never bypasses keyring paths, private-key directory
guards, installed-byte scans or any other payload checks. For upstream rows, renaming a member,
changing its bytes, repacking the container or placing it directly in the
source tree invalidates the exception. Each hit appears in the candidate
manifest's `public_test_key_hits` list with its complete nested path and pins.

Round 7 also permits repository rows with an exact `repository_path`, member
SHA-256 and provenance. Only `tests/suites/fixtures/f6-browser/fixture.key`
(`cb6e2d6e86def6f41c4c117bf9fe131628197da8722aa64b2cff01c19bb25b52`)
and `tests/suites/fixtures/f6-browser/untrusted.key`
(`0c065311f03e0fb1fb0474bc15d1dfec99e773518183b0771b3e965c15e61c1e`)
are approved: CiukiOS f6-browser test fixture, public, never a trust anchor.
Their [fixture README](../tests/suites/fixtures/f6-browser/README.md) records
their origin and use. These rows apply only to the selected repository members
of CIUKIOS.TXZ; moving a key, changing its bytes, or placing it in another
nested archive does not grant an exception. Installed-byte checks and all
keyring-path guards still apply. The allowlist comes from the built revision.

Rounds 8, 10 and 12 add eighteen `compressed_fixtures` rows in the same allowlist for
[NetSurf 3.11's original full-source release](https://www.netsurf-browser.org/downloads/source/):
four `libnsbmp/test/afl-bmp` and fourteen `libnsbmp/test/afl-ico` AFL corpus inputs.
Each row pins the original `NETSURF.TGZ` SHA-256, exact case-sensitive member
path, member SHA-256, byte size and project/version/file provenance. These
intentionally malformed inputs match gzip or LZMA-alone headers but cannot be
inflated. Round 10 adds the exact approved ICO member recognised by the LZMA-alone
header checks documented below. Round 12 approves seven additional ICO members
(18–27 bytes each) exposed by the bounded LZMA-alone decoder. Their rows are
retained exactly as proposed, including the historical pending-disposition
provenance wording; the Round 12 directive records their approval. The strict
source-input audit expects 37 exception hits: these eighteen corpus members,
thirteen Utah-GLX members and one repository GDI32 frame approved in Round 14,
three Dropbear public test keys and two repository TLS fixtures. For gzip,
[RFC 1952 sections 2.3.1 and 2.3.1.2](https://www.rfc-editor.org/rfc/rfc1952)
define the header, compression method and validation requirements. The decision
is to preserve upstream sources unchanged and exempt only these exact source
members from the decompression-failure refusal. Unlisted or modified malformed
archives still fail. The exception never bypasses key, path or private-payload
checks, never applies to installed files for these upstream/source rows, and
never suppresses findings in decompressed content. Renaming a member, changing
its size or bytes, or repacking its immediate container invalidates the match.
Hits use the existing `public_test_key_hits` manifest field (the field now also
records these non-key fixtures), including all pins, provenance and nested path.
The built-revision allowlist rule applies to these rows too.

Round 14 retains the strict concatenated-stream decoder and adds thirteen
historical Mesa Mac library/resource members from the unchanged
[Debian Utah-GLX 0.0-cvs-20010702 source tarball](https://archive.debian.org/debian/pool/main/u/utah-glx/utah-glx_0.0-cvs-20010702.orig.tar.gz).
Each is pinned by immediate container SHA-256
`e29dd047e6f3a150a59668a8e7568da141cc12894d51ac36af146117b027fee3`,
full member path, size and member SHA-256. `third_party/utah-glx-historical/UPSTREAM.json`
records the original acquisition and Debian source-control provenance.
These binary source-distribution members are not valid compressed archives;
the exact exceptions preserve the original upstream tarball.

The same `compressed_fixtures` schema also accepts a repository row with
`repository_path`, `member_sha256`, `size` and `provenance`, with neither
`member` nor `archive_sha256`. The sole approved row is
`tests/host/win32/gdi32/frames/rop16-000.bin`, 451 bytes, SHA-256
`6d576ea99efd8f76450319b5c443056a8d9c5c868bab391cddbbf584a5cdfdff`.
It is a public GDI32 RGB565 ROP frame, not a compressed stream. Repository
exceptions require a tracked path under `tests/`, disallow archive and key-like
extensions/names, and apply only to decompression failure after all existing
key/path/private-payload guards. Round 15 restricts these repository exceptions
to opaque data: gzip, bzip2, xz and other recognized container signatures cannot
receive one, even when decoding or checksum validation fails. LZMA-alone has
no fixed magic. Round 16 permits a repository exception only if the bounded
probe fails without returning a single decoded byte across all streams.
Completing an empty stream does not exclude it: the approved ROP frame has
an empty-stream prefix and then fails on its remaining 433 bytes. Any output
before failure excludes the exception, including one byte or output from a
later stream. Successful output still receives the recursive content audit;
failed nonempty repository probes refuse the file. When the exact repository
pin matches, the probe feeds input and requests output one byte at a time
until the first output, so a later decoder error cannot hide that prefix in
a larger call. This stricter eligibility probe does not reclassify unrelated
opaque upstream binary data. CPython's
[decoder error handling](https://raw.githubusercontent.com/python/cpython/3.14/Modules/_lzmamodule.c)
discards the call's output buffer on error. Resource-limit refusals remain
unconditional, and the Round 15 multi-stream policy remains in force. Gzip stays
identifiable by its [RFC 1952 header](https://www.rfc-editor.org/rfc/rfc1952#section-2.3.1)
even when its CRC is invalid. The tracked membership comes from the built
revision's selected source tree (HEAD for standalone host audits). It applies
to the direct repository input or its direct member in the verified CiukiOS
source tree, never to an arbitrary or nested archive's copied path. Changed
bytes, size, path or absent tracked membership invalidate the exception.

fx-rcpkg adds a separate generated-image row in `compressed_fixtures`, keyed by
`image_path`, `member_sha256`, `size` and `provenance`. The approved row is
`/CiukiOS/System/Win32/Fixtures/bad-dos-magic.exe`, 9216 bytes, SHA-256
`1103a770fbfb80ab506a7abd6e7a77c01d6f3467707d0813293d87d43fb9dfcd`.
It is generated by `scripts/win32/fixtures.py:synthetic()` from the
`bad-dos-magic` entry in `tests/host/win32/fixtures/corpus.json` (DOS magic
overwritten with zero). `scripts/win32/builtins.py` declares the generated
digest in `fixtures.json`; `scripts/build_image.py` verifies it when staging.
`scripts/native_layout_image.py:place()` maps the logical `/System/Win32/Fixtures/`
folder to `/CiukiOS/System/Win32/Fixtures/` in the candidate. The allowlist
pins this physical path only; the logical spelling grants no exception.

The scanner grants this exception only when the trusted Base or Games image
audit explicitly enables `allow_image_fixtures` for its top-level FAT volume
(`depth == 0`). The flag defaults to false and is never passed by recursive
container scans or separately extracted DOS-volume audits. fx-relaudit also
passes it for the Setup CD's El Torito boot volume, the CD's installation
medium (lead decision 4, fx-relaudit round 2, 2026-12-19). The grant is bound
to the same build-declared rows as on the Base image: the boot volume's files
must equal the CD manifest's `boot_image.files` rows (physical path, SHA-256,
size) as the Base volume's files equal the `build-manifest.json` payload rows,
and a fixture matches only its exact `compressed_fixtures` row (`image_path`,
`member_sha256`, `size`) with its same-volume `fixtures.json` declaration.
The Setup CD's `COMPONEN/F*.BIN` copies of these boot-volume files (on the
`6ee6fa421` CD, `F0001778.BIN` for `bad-dos-magic.exe` and `F0001850.BIN` for
`fixture.cab`) are not read again when byte-identical to the boot-volume file
at their `COMPONEN/SETUP.LST` destination; they carry no grant of their own
(fx-relaudit round 3, see the Setup CD rule below).
No other row, path or volume gains the exception (see the fx-relaudit rules
below). An embedded FAT volume cannot enable the exception through its own
manifest, including when wrapped in an archive. Only a direct installed member
of the eligible top-level volume can match at the exact case-sensitive image
path, whose digest also appears under its basename in that same FAT volume's
`/CiukiOS/System/Win32/Fixtures/fixtures.json`
(`schema: 1`, `files` mapping). A copied file elsewhere, a nested archive
member with that name, a nested volume member, a source file, missing declaration
or changed digest does not qualify. Image rows are restricted to this fixture
directory and cannot also specify repository or upstream identities. All existing raw
content, key, path and private-payload checks still run, and resource limits
still refuse unconditionally. The manifest itself receives the ordinary
installed-byte audit. Hits retain the row and full nested path in
`public_test_key_hits`. The Games edition auditor receives the same image rows
from the built-revision allowlist, with no source/key exceptions; its hits are
included in that manifest field too. Editing the local allowlist does not grant
an exception to an image whose built revision does not contain the row.

A tar archive's ignored bytes (member data padding, the end blocks and what
follows them) must be zero. The same allowlist's `tar_member_padding` rows
(exact keys `archive_sha256`, `repository_path`, `padded_members`,
`provenance`) excuse nonzero *member padding* (after a member's data or after
a PAX/GNU extension header's data) in one tracked upstream archive shipped
byte for byte: the tracked file (the compressed archive the tar is decoded
from) must have that SHA-256, one component of the nested audit path must be
that repository path (or its `ciukios/` source-tree member), and exactly
`padded_members` members must have nonzero padding. The end blocks and the bytes
after them keep the zero check, every member is still audited, and hits are
reported in `public_test_key_hits` with `tar_member_padding: true`. The one row
(lead decision 2026-12-24, 1.0.0-beta.1 dry run) is
`third_party/libXfont-1.4.1/libXfont-1.4.1.tar.bz2`, the X.Org release of
October 2009 (MD5 and SHA-1 as in its announcement), whose padding holds 44
members' stale text from the packer; a repacked archive would no longer be the
upstream file.

Research: the [XZ LZMA-alone format specification](https://raw.githubusercontent.com/tukaani-project/xz/master/doc/lzma-file-format.txt)
defines property, dictionary and size fields rather than fixed magic, so a
malformed PE can incidentally fit the header. The bounded decoder remains
unchanged. This exact generated PE produces bytes before its decode fails;
its explicit image exception therefore permits that failure, while Round 16's
zero-output restriction for repository rows and Round 18's zero-block rule
remain unchanged. [CPython's decoder](https://raw.githubusercontent.com/python/cpython/3.14/Modules/_lzmamodule.c)
can discard a call's output on error; the repository eligibility probe still
uses single-byte requests to enforce its stricter rule. Fixed-signature
archives never qualify for the generated-image exception, and successful
decodes still undergo the recursive audit. Round 2 keeps eligibility as a caller
decision rather than deriving trust from a contained manifest. Python's
[ZIP member API](https://docs.python.org/3/library/zipfile.html#zipfile.ZipFile.open)
exposes member bytes as streams; recursively recognizing a FAT image in those
bytes does not grant top-level image identity. The real FAT and ZIP-wrapped FAT
regression tests exercise that boundary with copies carrying their own manifests.

[Python's LZMA documentation](https://docs.python.org/3/library/lzma.html)
describes concatenated-stream handling; these exact data exceptions do not
restore either Round 13 acceptance branch. Corresponding-source inclusion
continues to follow [GPLv2 section 3](https://raw.githubusercontent.com/torvalds/linux/v6.12/LICENSES/preferred/GPL-2.0)
and [GPLv3 section 1](https://raw.githubusercontent.com/gcc-mirror/gcc/releases/gcc-14.2.0/COPYING3),
including build scripts and inputs. Signature behavior remains governed by
[GnuPG's detached-signature and verification commands](https://www.gnupg.org/documentation/manuals/gnupg/Operational-GPG-Commands.html).

The pinned [Dropbear 2026.94 upstream release](https://matt.ucc.asn.au/dropbear/releases/)
(`DROPBEAR.TBZ`, archive SHA-256
`e098034a843699200c8c977a991fff73159735bf795d5f72ef672c41a6b1ae81`)
contains these public LibTomCrypt test vectors:

| Exact member | Member SHA-256 |
| --- | --- |
| `dropbear-2026.94/libtomcrypt/testprof/test.key` | `76ec7faebdc42a4de35ca70024c2d273e9f7856ca61612e89f5f66350ba8cf5f` |
| `dropbear-2026.94/libtomcrypt/tests/test.key` | `76ec7faebdc42a4de35ca70024c2d273e9f7856ca61612e89f5f66350ba8cf5f` |
| `dropbear-2026.94/libtomcrypt/tests/test_dsa.key` | `8a44ced5b373b6124f56bb33577a98585cce3d65671e5303384c4236f9b4d41c` |

The RSA files are identical; upstream `tests/rsa_test.c` identifies `test.key`
as its import/export fixture, and `tests/dsa_test.c` identifies `test_dsa.key`.
The original archive remains unchanged. Additional upstream exceptions need the same
reviewed provenance and three exact matches, never a filename wildcard.

The recursive reader recognizes ZIP and tar containers by content. Its tar
suffix aliases cover `.tar`, `.tar.gz`/`.tgz`, `.tar.bz2`/`.tbz`/`.tbz2`
and `.tar.xz`/`.txz`, without case sensitivity; this includes `DROPBEAR.TBZ`.
Suffixes are hints only: a DOS DEBUG script named `TEST0C.DEB` is plain data,
while actual ar bytes starting with `!<arch>\n` are read as an ar archive under
any name (fx-relaudit, below); thin archives (`!<thin>\n`) are refused. The
lead's fx-relaudit round 2 decision of 2026-12-19 replaces the Round 6 rule that
refused ar bytes under any name: the SDK's static libraries are ar archives and
are now audited member by member.
Gzip, bzip2, xz, ZIP and tar ustar/GNU signatures identify container content;
damaged streams with these signatures are refused. Unsupported signatures
(including 7z and RAR) also cause refusal instead of bypassing recursion.
An extension by itself cannot establish archive content. The formats follow
Python's [tar reader](https://docs.python.org/3/library/tarfile.html)
and [ZIP reader](https://docs.python.org/3/library/zipfile.html).
Known unsupported signatures are refused even after renaming, as defined by
upstream libarchive's readers for
[7z](https://raw.githubusercontent.com/libarchive/libarchive/master/libarchive/archive_read_support_format_7zip.c),
[RAR](https://raw.githubusercontent.com/libarchive/libarchive/master/libarchive/archive_read_support_format_rar.c),
thin [ar](https://raw.githubusercontent.com/libarchive/libarchive/master/libarchive/archive_read_support_format_ar.c),
[cpio](https://raw.githubusercontent.com/libarchive/libarchive/master/libarchive/archive_read_support_format_cpio.c)
and [Zstandard](https://raw.githubusercontent.com/libarchive/libarchive/master/libarchive/archive_read_support_filter_zstd.c).
Single-file [gzip](https://docs.python.org/3.13/library/gzip.html),
[bzip2](https://docs.python.org/3.13/library/bz2.html) and
[xz](https://docs.python.org/3.13/library/lzma.html) streams are also decompressed and recursively checked,
including renamed containers. This preserves existing public compressed
GeoJSON and patch inputs while checking their contents with the same guards.

Legacy LZMA-alone streams also recurse, regardless of filename. They have no
fixed magic string. Plausible properties and the mandatory zero range-coder
initialization byte trigger an explicit `FORMAT_ALONE` decode, with arbitrary
dictionary sizes, including values excluded by auto-detection heuristics.
The probe spools decoded bytes into the audit scratch directory, with limits
of 64 MiB input, 256 MiB output, 64 MiB decoder memory and five seconds;
32 KiB input/output chunks bound each native decoder call. Tar detection
uses only uncompressed input after the strict outer decoder so its auto
decoder cannot allocate an unlimited LZMA dictionary before this probe. Oversized dictionaries are
probed with a 63 MiB window: an early data error before any possible reference
can exceed that window proves invalid data; a valid or inconclusive oversized
stream refuses the memory budget. Rewritten probe bytes never enter the
recursive audit. Limits and identified truncation refuse the archive.
Every concatenated LZMA-alone stream is decoded to the end under shared
input, output and elapsed-time budgets; each decoder has the same memory cap
and is released before the next allocation. Decoded bytes and stream offsets
are spooled to scratch. Round 15 refuses files containing more than one
LZMA-alone stream unless an exact upstream fixture pin authorizes them; no
release input currently needs such an exception. Checking combined output and
individual streams alone misses content split across later stream boundaries.
Single-stream output is recursively audited, including empty streams.
After any complete stream, invalid trailing bytes or a
truncated later stream refuse the archive, including after noncanonical
headers or a declared zero output size, subject only to the exact zero-output
repository pins described above and the existing upstream pins. This follows Python's
[concatenated-stream semantics](https://docs.python.org/3/library/lzma.html#lzma.LZMAFile)
and [unused-data contract](https://docs.python.org/3/library/lzma.html#lzma.LZMADecompressor.unused_data);
the release audit additionally refuses invalid trailing data and unpinned
multi-stream files. The upstream [LZMA-alone format, section 1](https://raw.githubusercontent.com/tukaani-project/xz/master/doc/lzma-file-format.txt)
also describes differences between tools handling concatenated files; the
single-stream release policy avoids relying on one tool's interpretation.
Invalid non-magic data with no identifying header
hint remains ordinary data; previous damaged-container refusals and all
approved exact-match exceptions remain in force. Short opaque headers unable
to initialize a range coder are insufficient evidence of compression.
This follows the upstream
[LZMA-alone format](https://raw.githubusercontent.com/tukaani-project/xz/master/doc/lzma-file-format.txt),
[distinction between picky auto-detection and explicit decoding](https://raw.githubusercontent.com/tukaani-project/xz/master/src/liblzma/common/alone_decoder.c),
[range-coder initialization](https://raw.githubusercontent.com/ip7z/7zip/main/C/LzmaDec.c)
and Python's [bounded incremental decoder](https://docs.python.org/3/library/lzma.html#lzma.LZMADecompressor).
ARJ (`60 ea`), lzip (`LZIP`) and Unix compress (`1f 9d`) signatures join
the unsupported-format refusals. Their signatures are recorded in the upstream
[file magic database](https://raw.githubusercontent.com/file/file/master/magic/Magdir/archive)
and libarchive's [compress reader](https://raw.githubusercontent.com/libarchive/libarchive/master/libarchive/archive_read_support_filter_compress.c).
Plain data with an archive suffix still passes the container classification.

#### fx-relaudit: cabinets, ar archives, pinned payloads and the Setup CD

The release-candidate media carry Microsoft cabinets (the generated
`/CiukiOS/System/Win32/Fixtures/fixture.cab`) and ar archives (the SDK's
`/CiukiOS/System/sdk/lib/*.a`). Both are now containers the audit reads, with
the depth, path, duplicate-name, size and key guards of the other readers.

- Cabinet (`MSCF` at offset 0), following
  [[MS-CAB]](https://download.microsoft.com/download/4/d/a/4da14f27-b4ef-4170-a6e6-5b1ef85b1baa/%5bms-cab%5d.pdf)
  (2011-03-04) sections 2.1-2.5 and 3.1. Every byte is accounted for: the
  header's reserved fields are zero, the version is 1.3, `cbCabinet` equals the
  file size, and the header, folder table, file table and each folder's data
  blocks are contiguous up to that size. Cabinet sets (`PREV`/`NEXT`), split
  blocks (`cbUncomp` 0), continued files, unknown flags, attributes or
  compression types, and folder bytes no file owns are refused. Reserve areas
  are audited as metadata views. Names follow `_A_NAME_IS_UTF` (strict UTF-8,
  otherwise ASCII); control characters, absolute names, `..`, private keyring
  paths and case-insensitive duplicates are refused for every cabinet.
  Stored and MSZIP folders are decoded into the audit scratch: each MSZIP block
  is `CK` plus one complete RFC 1951 stream that may refer to the previous
  32 KiB of output, at most 32 KiB decoded and 32 KiB + 12 bytes compressed
  ([[MS-MCI]](https://officeprotocoldoc.z19.web.core.windows.net/files/MS-MCI/%5bMS-MCI%5d.pdf),
  2016-10-17, section 2). A nonzero `csum` must match. Output is limited to
  256 MiB per cabinet, all folders together (fx-relaudit round 3: every
  folder is decoded into the scratch before any member is read). Every member
  is then audited like a ZIP member.
- A cabinet whose folders cannot be decoded (Quantum, LZX, a damaged block or
  checksum) is refused, unless it is a build-declared image fixture: its exact
  `compressed_fixtures` row (`image_path`, `member_sha256`, `size`,
  `provenance`) and same-volume `fixtures.json` declaration, granted only by an
  eligible top-level image audit as for `bad-dos-magic.exe`. It then passes as
  opaque bytes, listed in `public_test_key_hits`. The row never excuses a layout
  or name refusal, and a decodable cabinet with a row is still read member by
  member.
- ar (`!<arch>\n`), following [FreeBSD ar(5)](https://man.freebsd.org/cgi/man.cgi?query=ar&sektion=5):
  60-byte headers ending in `` `\n ``, decimal and octal fields of digits padded
  with spaces, a newline pad after odd members and no bytes after the last
  member. GNU/SVR4 `/` and `/SYM64/` symbol tables and BSD `__.SYMDEF` tables are
  accepted only first, the `//` long-name table only before every member, and
  `/N` references only inside it; BSD `#1/N` names precede their data. Tables
  are audited as metadata views; names follow the safe-path and duplicate rules.
  A cabinet or ar file that a ZIP directory search also matches is refused as
  ambiguous.
- Installed bytes pinned by SHA-256 to a public upstream release at the built
  commit (the shareware and Games-edition pins) can fit the magic-less
  LZMA-alone header without being compressed (for example game demos and
  saves). There is no class rule (lead decision 3, fx-relaudit round 2): each
  such file needs its own `compressed_fixtures` row with `volume_path` (its
  path inside the FAT volume that holds it, no leading slash), `volume` (that
  volume image's own path in its medium, fx-relaudit round 3), `member_sha256`,
  `size` and `provenance` naming the pin. Only a direct member of that FAT
  volume at exactly that path, with exactly that digest and size, whose digest
  is also pinned at the built commit, matches. The volume is known only for a
  FAT image that is a direct member of a top-level medium (the Base or Games
  disk, the CD boot volume) and for a volume the Games audit extracts from its
  known path (`/system/dos/UNIFIED.IMG`); a volume found inside a container, or
  stored under another path, binds no row. When its LZMA-alone probe fails it passes
  as opaque bytes, listed in `public_test_key_hits` with `pinned_payload: true`.
  Successful decodes still recurse and their failures still refuse. A row
  cannot also name a repository, upstream or image identity. The six rows are
  `DUKE3D/DEMO3.DMO` and `GAME/DUKE3D/DEMO3.DMO` (Duke Nukem 3D shareware,
  `third_party/games/duke3d-shareware/UPSTREAM.json`), and
  `GAME/DESCENT2/D2DEMO.DEM`, `GAME/DUKE2/NUKEM2.-NM`, `GAME/HOCUS/HOCUS.SAV`
  and `GAME/WACKY/WACKY.CFG` (Games-edition pins in
  `tests/dos-titles/games20.json`), all with `volume`
  `System/dos/UNIFIED.IMG`.
- The Setup CD's El Torito boot image is audited first: its raw bytes get the
  installed-byte checks, then its FAT volume is audited as a trusted top-level
  image against `boot_image.files` in physical paths (`physical_path`), with
  the image-fixture eligibility. The boot catalogue named by the ISO command's
  `-c` must match `iso.catalog_file_sha256` and parse as one El Torito 1.0
  validation entry (word sum zero, key `55 AA`) and one initial entry with zero
  reserved bytes, as in the
  [El Torito specification](https://pdos.csail.mit.edu/6.828/2018/readings/boot-cdrom.pdf)
  (Phoenix/IBM, 1995-01-25) sections 2.1-2.2; it is never interpreted as a
  compressed stream. A `COMPONEN/F*.BIN` file is not read a second time when it
  is byte-identical (size and SHA-256) to the boot-volume file at its
  `COMPONEN/SETUP.LST` destination, which was audited under its real name.
  Under lead decision 4 this carries the boot volume's build-declared rows over
  to those copies and to nothing else (fx-relaudit round 3): on the
  `6ee6fa421` CD they are `COMPONEN/F0001778.BIN`
  (`/System/Win32/Fixtures/bad-dos-magic.exe`, the `image_path` row),
  `COMPONEN/F0001850.BIN` (`/System/Win32/Fixtures/fixture.cab`, decoded as a
  cabinet in any case) and `COMPONEN/F0000032.BIN` (`/system/dos/UNIFIED.IMG`,
  which holds the pinned `DUKE3D/DEMO3.DMO`). `build_cd.py` assigns the
  `Fnnnnnnn.BIN` names, so they can change between builds; the rule is the
  byte identity, not the name. A copy that differs from its boot-volume file is
  read at ISO level, where no image or volume row applies.
  CD-only components in that catalogue (the optional SoundFont bank) join the
  CD eligibility check, as in `build_cd.py`.
- Native layout 1 (`docs/validation/fx-layout.md`): Base and Games FAT audits
  compare physical paths, mapping every moved payload through
  `native_layout.placement` and adding the boot marker bound by
  `marker_sha256`; files read by name from those images use the same mapping.
- The ready image's generated account seed and `bootstrap.state` (the
  `provisioning` record, user-security contract 5.2) are disk-only system state,
  checked against their payload rows and kept out of the component
  eligibility check, as `build_cd.py` keeps them off the Setup medium.
- The CIUKIOS source archive holds the working-tree bytes of the build. Where
  the built commit's `.gitattributes` convert files on checkout (the FreeDOS
  trees' `eol=crlf`, `working-tree-encoding`, `ident`), the expected blob ids
  are those of Git's own conversion at that commit
  ([gitattributes(5)](https://git-scm.com/docs/gitattributes)), with
  `core.autocrlf`, `core.eol` and `core.attributesFile` pinned so personal
  configuration cannot change them. External filter drivers are refused.


#### fx-relaudit round 2: build-host paths, notices, host-text and produced sources

Lead decisions of 2026-12-19 on the round-1 questions:

- Build-host paths. Every recipe of the sixteen modules that carried a
  build-host home path (Mesa 6.5.3, 6.2.1, 7.11.2 and 21.3.9
  `CIUKIGL-*.DLL`, `GLIDE2X/3X-VOODOO2.DLL`, `opengl32.dll`, Wine
  `ntdll.dll`) compiles with `-ffile-prefix-map=<repository>=.`, which in
  clang 23 remaps `__FILE__`, `__builtin_FILE()` and debug-info paths and
  implies `-fmacro-prefix-map`/`-fdebug-prefix-map`
  ([Clang command line reference](https://clang.llvm.org/docs/ClangCommandLineReference.html)).
  The flag builders are `sdk/gallium/profiles.py` (`prefix_map_flags`, every
  Gallium/libdrm/Voodoo/historical PE unit), `sdk/mesa/build.py` (C and
  assembly; Glide reuses it), `sdk/mesa-historical/build.py`,
  `sdk/utah-historical/target.py`, `scripts/win32/opengl32.py` and
  `scripts/win32/builtins.py`. The cached GL modules rebuild because their
  input keys hash those recipe files (`scripts/win32/glmodules.py`,
  `scripts/win32/voodoo.py`); Mesa 7.11.2 objects rebuild because the command
  signature changes; `ntdll.dll` and `opengl32.dll` rebuild on every
  `make apps`. CodeView build-info records keep the command line in `.debug$`
  sections, which `lld-link` without `/debug` does not copy into a DLL.
- `build-manifest.json` names the kernel, the SDK `size_output` evidence and
  `dos.licenses` by repository-relative paths.
- The notices of dosfsck, linux-drm-6.1.100, linux-netport2-6.12 (NOTICE and
  PATCHES.md), linux-pcmcia-6.12 (NOTICE and pcmciautils `COPYING`) and the
  i740, mga, openchrome, r128 and trident X.Org drivers are installed under
  `/system/licenses/` (`RELAUDIT_NOTICES` in `scripts/build_image.py`).
- CD-ROM drivers (decision 1). The Startup Disk takes SHSUCDX 3.08a from the
  FreeDOS 1.3 package (`third_party/freedos/1.3/rescue/shsucdx.zip`, checked
  against the distribution's
  [verify.txt](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.3/official/verify.txt)
  and the package record's `SHA:` field) and XCDROM 2.2 from its upstream
  release (`third_party/xcdrom-2.2`, see its README and the FreeDOS 1.0
  [xcdroms.lsm](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.0/pkgs/xcdroms.lsm)).
  Nothing from `third_party/drivers` enters a public archive.
- Allowed host text (decision 5). The Mesa 21.3.9 notice ships verbatim and
  its envytools copyright lines contain a home-directory path. The inventory's
  `allowed_host_text` rows (`path`, `sha256`, `size`, `repository_path`,
  `provenance`) excuse that one finding kind, only for the exact installed path
  with the exact SHA-256, which must equal the tracked repository file at the
  built commit. The same row also covers that file's copy on the Setup CD
  `\LICENSES` folder when `LICENSES/INDEX.TXT` maps the `Lnnnn.TXT` name to the
  same path, digest and size, and the raw scan of the El Torito boot image only
  where every host-path match lies inside the clusters of that file. The
  extents come from the FAT cluster chain (`mshowfat`,
  [mtools manual](https://www.gnu.org/software/mtools/manual/html_node/mshowfat.html))
  placed by the data-region formula of the
  [Microsoft FAT specification 1.03](https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc)
  (FirstDataSector = reserved + FATs × FAT size + root sectors; cluster N at
  (N − 2) × sectors per cluster), and their bytes must hash to the row. Every
  other finding kind of that file, and the same bytes at any other path, still
  fail.
- Source inventory (decision 6). FreeDOS and dosfsck sources are expected in
  the produced `UNIDOS.TXZ` archive. Rows whose source is a produced archive
  are checked against its members: `archive_members` maps archive member names
  (or prefixes ending in `/`) to repository paths, by default
  `ciukios/<path>`; each mapping needs at least one member, and each member's
  Git blob id must equal the tracked file at the built commit.

#### fx-relaudit round 3: public copies of private-root bytes

The public XCDROM 2.2 archive `third_party/xcdrom-2.2/xcdrom22.zip` (round 2,
decision 1) has the same bytes as `third_party/drivers/xcdrom.zip` in the
owner's private driver pack, which stays unchanged. The audit refuses any
payload with the bytes of a private-root file (`private payload content`), so
`UNIDOS.TXZ`, which carries the public archive as corresponding source, would
stop the release. The lead's round-3 rule (2026-12-19) admits such a public
tracked file only by an explicit `private_duplicates` row in
`config/release-sources.json`:

- `repository_path` (the public file, outside every private root), `sha256`,
  `size`, `provenance` (the upstream origin: a URL, or a package and version)
  and `private_path` (the private file it duplicates, inside a private root).
- At the built commit the public file must have exactly those bytes, and the
  private file the audit indexes must exist with exactly those bytes.
- The row matches only that file's own source member `ciukios/<repository_path>`
  as a direct member of the decoded stream of a top-level `\SOURCES` archive,
  with the row's SHA-256 and size, and only while the private files with those
  bytes are exactly the one the row names. A renamed copy, another path, an
  installed or top-level copy, a copy nested in another archive, or bytes that
  a second or a different private file also holds stay refused. The admitted
  archive's members keep every guard, and each admission is listed in
  `public_test_key_hits` with `private_duplicate: true`.
- Rows name whole public files only. The members of the SHSUCDX and XCDROM
  archives, and their installed copies in `/System/Rescue`, get the plain
  private-content check; none of them equals a private-root file.

The one row is `third_party/xcdrom-2.2/xcdrom22.zip` (SHA-256
`16d0b22bb687012bb48e098da2479ff5ee0d9a7643d4cb9ecd73b8502d2b0ddc`, 39605
bytes, upstream
<https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/dos/cdrom/xcdrom/xcdrom22.zip>)
for `third_party/drivers/xcdrom.zip`. The FreeDOS 1.3 SHSUCDX package
(`third_party/freedos/1.3/rescue/shsucdx.zip`) differs from the private
`third_party/drivers/shsucdx.zip` and needs no row.

ZIP path checks run on `ZipInfo.orig_filename` and on raw filename bytes from
both the local and central headers before reading members, including empty
directories. NUL, control characters (including decoded Unicode C1 controls),
different names or different name encodings in those headers are refused.
Valid CP437/UTF-8 names and ZIP64 offsets retain support. Round 17 refuses
self-extracting preambles and other ignored ZIP prefixes. The header layout follows
[PKWARE APPNOTE sections 4.3.7 and 4.3.12](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT);
the separate raw check is necessary because
[CPython ZipInfo](https://raw.githubusercontent.com/python/cpython/3.13/Lib/zipfile/__init__.py)
truncates `filename` at the first NUL while retaining `orig_filename`.

Archive content is classified before the FAT heuristic: incidental partition
bytes in FreeDOS `rescue/fdisk.zip` must not prevent
recursion. A one- or two-sector boot record is source, not a filesystem image.
For larger candidates, the FAT guard applies when the bytes cover the BPB's
declared volume or extend beyond the reserved sectors plus one FAT. Complete
and truncated filesystem images that reach that boundary still undergo the
FAT payload audit. This uses `BPB_TotSec16/32`, `BPB_RsvdSecCnt` and
`BPB_FATSz16/32` from Microsoft's [FAT specification, sections 2–3](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf).

Round 17 accounts for bytes that permissive readers normally skip. Container
selection uses compression signatures and tar headers at offset zero before
the ZIP reader's backwards search. This lets a tar contain a ZIP member while
preventing an appended ZIP from hiding another container. Every ZIP must have
contiguous local records, member data, optional validated data descriptors,
the central directory, optional validated ZIP64 end records and the exact
declared archive comment ending at EOF. Prefixes, gaps, overlaps and trailers
are refused. ZIP64 numeric extras must match their interpreted values; other
extra-field payloads and entry/archive comments are independent views through
the complete recursive detector. Directory data is refused. Stored, deflate,
bzip2 and LZMA member streams must consume exactly their declared bytes and
produce exactly their declared size; normal member reads still verify CRCs.
These boundaries follow [PKWARE APPNOTE 4.3 and 5.8](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT),
while [Python's ZIP documentation](https://docs.python.org/3/library/zipfile.html#zipfile.ZipFile)
explains why a backwards search alone accepts appended archives.

Gzip, bzip2 and xz are decoded before tar inspection, in 64 KiB buffers spooled
to disk. Each must contain exactly one complete stream, with no trailing bytes
(including padding or another stream). The policy deliberately refuses even
legal xz stream padding or concatenation unless separately approved: checking
only combined output misses views beginning at later stream boundaries.
The incremental decoders expose [zlib unused data](https://docs.python.org/3/library/zlib.html#zlib.Decompress.unused_data),
[bzip2 unused data](https://docs.python.org/3/library/bz2.html#bz2.BZ2Decompressor.unused_data)
and [LZMA unused data](https://docs.python.org/3/library/lzma.html#lzma.LZMADecompressor.unused_data).
The format rules are [RFC 1952, section 2.3](https://www.rfc-editor.org/rfc/rfc1952#section-2.3)
and [xz sections 2 and 2.2](https://tukaani.org/xz/xz-file-format.txt).
Gzip optional extra-field payloads, names and comments also receive complete
independent audits. Xz has a 128 MiB decoder-memory cap, accommodating the
64 MiB preset-9 dictionary plus overhead ([upstream memory requirements](https://tukaani.org/xz/man/xz.1.html));
LZMA-alone keeps its earlier budgets.

Uncompressed tar validation retains the physical extension headers normally
hidden by [CPython's TarInfo processing](https://raw.githubusercontent.com/python/cpython/3.13/Lib/tarfile.py).
Member padding and end blocks must be zero; nonzero trailers, gaps, overlaps,
non-file payloads and sparse layouts are refused. PAX records must be complete;
their keys and values receive independent audits, as do extension payloads.
GNU long-name fields cannot hide nonzero data after a NUL terminator. An
unused tar header region must be zero, string fields allow only NUL/space
padding after their terminator, and ASCII numeric fields cannot hide non-octal data.
Unused link fields and owner/group strings receive independent audits. Round 18
requires a valid first 512-byte header before selecting the tar reader: the
checksum and numeric fields must parse, with POSIX/GNU magic or a V7 header.
[CPython's `TarInfo.frombuf`](https://raw.githubusercontent.com/python/cpython/3.13/Lib/tarfile.py)
distinguishes a zero end block from a member header; opening a `TarFile` alone
also accepts an empty-tar interpretation and is not sufficient recognition.
A zero-block prefix therefore stays plain data through the other recognizers,
without a synthetic tar-tail view or any new exception. The key detector still
checks a packet stream after leading zero blocks using the same
[OpenPGP framing and key-body validation](https://www.rfc-editor.org/rfc/rfc9580.html#section-4.2).
A whole zero first block also does not identify a magic-less LZMA-alone
container: zero properties, dictionary and output size can be interpreted as
degenerate empty streams. Initial classification leaves that block as raw
data. It does not create a decoded/tail view. Other magic-less candidates keep
the bounded decoder and Round 16 exact-pin rule, including zero headers after
an already recognized stream. The lack of a fixed signature and permissive
numeric header decoding are documented by
[liblzma's alone decoder](https://raw.githubusercontent.com/tukaani-project/xz/master/src/liblzma/common/alone_decoder.c).
Real tar archives retain all Round 17 padding and trailer refusals. Decompression retains
the original container digest for approved upstream pins and preserves
repository identity only through the verified source-tree compression layer.
No additional fixture pins are implicitly approved by these layout checks.

Only members within source archives use POSIX path rules, permitting `:`, `,`
and `+` in upstream fuzz-test filenames while refusing absolute paths, `..`,
NUL and control characters. Files placed on the CD keep the stricter payload
path rule. The distinction follows the POSIX [filename and pathname definitions](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/V1_chap03.html)
and Python's [tar path safety guidance](https://docs.python.org/3/library/tarfile.html#extraction-filters).
The Open Group site was unavailable during Round 7 research; the Austin
Group's [POSIX base-definitions draft, filename definition on page 57](https://open-std.org/jtc1/sc22/open/n3232/xbdtext.pdf#page=57)
supplied the same filename rule. The stricter control/traversal exclusions
remain release policy.
This follows GnuPG's documented [agent private-key storage](https://www.gnupg.org/documentation/manuals/gnupg/Agent-Configuration.html)
and [default home and legacy secret keyring](https://www.gnupg.org/documentation/manuals/gnupg/GPG-Configuration.html).
A null `key_id` permits dry runs only. Every edition's prefixed checksum file,
the top-level checksum file and each edition's uploaded `SHA256SUMS` receive a
detached armored signature:

```bash
gpg --homedir <configured-keyring-directory> --batch --yes \
  --local-user 3ED811E6B0F7A9A8629F05F95228562F1CA9E303 --detach-sign --armor \
  --output SHA256SUMS.asc SHA256SUMS
gpg --homedir <configured-keyring-directory> --batch --verify SHA256SUMS.asc SHA256SUMS
```

The packager immediately verifies each signature and requires the configured
signer fingerprint in GnuPG's `VALIDSIG` status, accepting that primary key's
signing subkey. It verifies again before uploading. Missing keys, signatures,
wrong signers, signing failures and verification failures block publication.
Approval records still bind the images and source; signatures authenticate
the final checksums and do not replace owner approval. Dry runs use the real
temporary packager and checksums, but only record signing commands as planned:
they do not call GnuPG or manufacture `.asc` files. Publication stays suspended
in `config/release-policy.json`.

This follows the primary GnuPG documentation for
[detached signatures and explicit verification inputs](https://gnupg.org/documentation/manuals/gnupg/Operational-GPG-Commands.html),
[ASCII armor and output files](https://gnupg.org/documentation/manuals/gnupg/GPG-Input-and-Output.html),
[explicit home-directory selection](https://www.gnupg.org/documentation/manuals/gnupg/GPG-Configuration-Options.html),
and the upstream [machine-readable VALIDSIG status](https://raw.githubusercontent.com/gpg/gnupg/gnupg-2.4.7/doc/DETAILS).
The [Gpg4win compendium](https://www.gpg4win.org/doc/en/gpg4win-compendium.html)
documents the Windows tools. Testers on Linux should import the public release
key, compare its full fingerprint with a trusted CiukiOS announcement, then run:

```bash
gpg --import ciukios-release-key.asc
gpg --fingerprint <published-full-fingerprint>
gpg --verify SHA256SUMS.asc SHA256SUMS
sha256sum --ignore-missing -c SHA256SUMS
```

On Windows install Gpg4win, run those three `gpg` commands in PowerShell, then
use `Get-FileHash .\<downloaded-file> -Algorithm SHA256` and compare the entire
hash with that filename's line in the verified checksum file. Require a good
signature from the trusted fingerprint and a matching hash for every file
used. Checksum-only alternatives are `sha256sum --ignore-missing -c SHA256SUMS`
on Linux and `certutil -hashfile <downloaded-file> SHA256` on Windows. These
detect corruption but do not authenticate the publisher. These instructions
also ship in [the tester guide](beta-testers.md).

The dry-run manifest records final temporary artifact hashes, planned signature
commands and selected/required editions. `cd_size` records actual ISO bytes,
configured limit and headroom in bytes and 2048-byte sectors. An over-limit ISO,
missing limit or inconsistent headroom refuses packaging. Rebuild the public
CD after changing sources: old manifest headroom is not evidence for the new
archive. The default 360,000-sector limit is 737,280,000 bytes.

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

### Candidate dry run without the owner

Omit both `--approved-*` hashes for a candidate dry run. It reads no approval
from `config/release-policy.json`, takes the candidate hashes from the build
manifests, runs every audit below and prints the manifest of each artifact
(final SHA-256 of temporary packages, members of ZIP/OVA containers and planned signatures); publication
stays refused until the owner approves both hashes. See
[candidate release validation](validation/fx-relbeta.md) for the edition matrix and the
lead's QEMU checklist.

```bash
python3 scripts/release_stable.py --version 1.0.0-beta.1 --dry-run \
  --manifest-out build/codex/relbeta-manifest.json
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
All clean dry runs now create, verify and delete temporary packages under
`build/codex`, including VM disk conversions. `--with-conversions` remains a
compatibility alias. No image is rebuilt. Allow disk space for the prepared
packages and conversions; use the lead's existing capped release scope.

Fetch tags before an offline preview. Dry run validates both disks and the CD,
prints all three release identities and conversion/publication commands, and writes no
retained release outputs or network requests. Exact existing tags are refused locally;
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

### CD gates on VirtualBox, VMware and QEMU

The six gates `qemu-cd-boot`, `qemu-cd-install`, `virtualbox-cd-boot`,
`virtualbox-cd-install`, `vmware-cd-boot` and `vmware-cd-install` are recorded
with `scripts/vm/qualify_cd.py` on the final Setup ISO, one run at a time,
after the QEMU suites have finished. The tool refuses to start (exit 2, with
nothing created in `--out` or `build/vm-gates/.work/`) while any
`qemu-system`, `scripts/test/run.py`, VirtualBox or VMware VM process runs,
while the runner's common lock or any runner slot lock is held (it holds them
all for the whole run, so no runner can start beside it), while a full build
runs, with less than 2 GiB `MemAvailable`, when no VNC port in 5901–5999 is
free (VMware), or when a QEMU path contains a comma. It also refuses media
that do not match the build manifests beside the ISO
(`build/f0/build-manifest.json` and `build/f0/cd-manifest.json`):

- the ISO SHA-256 must be `cd-manifest.json` `iso.sha256` (and
  `build-manifest.json` `cd.iso_sha256` when present);
- `--disk-sha256` must be `build-manifest.json` `image_sha256` and
  `cd-manifest.json` `build.disk_image_sha256`;
- both manifests must name the same `git_revision`, and that revision is the
  `--source-commit` the tool prints for the record;
- the checkout running the tool must be at that revision. Run it in the tree
  that built the media. If that tree has moved on (for example after a merge
  or a recorded gate was committed), pass `--source-commit <git_revision>`:
  it must equal the manifests' revision, and the report keeps both commits;
- in both cases the files that define the run must be unchanged from that
  revision in the working tree (`git diff --name-only <revision> --`):
  `scripts/test/setup_install.py`, `acceptance.py`, `setup_cd.py`,
  `quiesce.py`, `tests/suites/f9-setup-install.json`,
  `tests/suites/f9-setup-real.json`, `tests/suites/fixtures/setup-welcome.json`,
  the three published VM configuration files in `scripts/vm/` and
  `scripts/release_stable.py`. The tool itself may be newer.

Media built from a tree with uncommitted changes (`git_dirty`) are accepted,
logged and named in the note. Run each command and read its result before the
next:

```bash
D=$(python3 -c 'import json; print(json.load(open("build/f0/build-manifest.json"))["image_sha256"])')
python3 scripts/vm/qualify_cd.py --hypervisor qemu --gate cd-boot \
  --iso build/f0/ciukios-setup.iso --disk-sha256 $D --out build/vm-gates/qemu-cd-boot
# then qemu cd-install, virtualbox cd-boot, virtualbox cd-install,
# vmware cd-boot, vmware cd-install (--out build/vm-gates/<hypervisor>-<gate>)
# From a checkout at another commit: add --source-commit <manifests' git_revision>.
```

`--out` must be new or empty. It keeps only `serial.log` (COM1, with the
fixture passwords replaced by `<private>`), PNG screenshots, `report.json`
and `qualify.log`. The VM lives in `build/vm-gates/.work/` and is always
powered off and deleted (VirtualBox `unregistervm --delete` after the CD is
detached; VMware `vmrun stop hard` and its folder; QEMU `quit` and its
folder). VMware is always sent `vmrun stop hard` during cleanup, whatever
`vmrun list` says. A VirtualBox VM in any state but powered off (aborted
or `gurumeditation` included) is sent `controlvm poweroff`. If the tool
cannot see the VM powered off, or a VirtualBox VM still registered, it keeps
the work folder, names it in `report.json` (`cleanup.work_kept`) and fails
the run: inspect and remove it by hand. SIGINT, SIGTERM and SIGHUP are
ignored while the cleanup and the report run (`signals_ignored_during_cleanup`
lists any that arrived), so an interrupt cannot leave a VM registered or
running. A cleanup that hangs stops only with Ctrl-\\ (SIGQUIT) or
`kill -9`; then check `VBoxManage list runningvms`, `vmrun list` and
`build/vm-gates/.work/` by hand. A VMX copy without an
`ide1:0.startConnected` line (a missing key means connected) gets the line
`ide1:0.startConnected = "FALSE"` when the CD is detached. The ISO's
`cd-manifest.json` must say `source_matches_build: true`.
The tool prints the `scripts/release_gates.py record` command with
the hypervisor version, configuration hash, memory, media hashes, host-side
controls and observations in `--note` and `--output` pointing at
`qualify.log`. It never records a gate: the lead checks `report.json` and
the screenshots, then runs the printed command. Exit status 0 is PASS, 1
FAIL (with the last 40 serial lines and `failure.png` in the report).

Configuration and host-side controls (not guest devices; each is listed in
the note):

- VirtualBox: `scripts/vm/ciukios-virtualbox.sh` creates the VM (512 MB,
  PS/2, COM1 to `serial.log`). The tool starts it `--type headless`, types
  with `controlvm keyboardputscancode`, takes `controlvm screenshotpng` and
  detaches the CD with `storageattach --medium emptydrive`. Only `VMState`
  `poweroff` or `saved` counts as a power off (`aborted`, `aborted-saved` and
  `gurumeditation` as a crash); a failed `showvminfo` call counts as still
  running. After a power off the tool waits until `showvminfo` no longer
  prints `SessionName` (the session is unlocked), and it retries
  `storageattach` and `startvm` for 30 s (`unregistervm` 15 times), because
  VBoxHeadless can hold the session lock for a moment after `VMState` is
  already `poweroff`.
- VMware: `scripts/vm/ciukios-vmware.py` renders the VMX (512 MB, COM1 to
  `serial.log`). The tool appends `RemoteDisplay.vnc.enabled = "TRUE"`,
  `.port`, `.ip = "127.0.0.1"`, `.keyMap = "us"` and `msg.autoAnswer =
  "TRUE"` (a `nogui` VM answers its own dialogs with the default answer
  instead of waiting for a host prompt) to its own copy (no VNC password),
  starts it with `vmrun -T ws start <vmx> nogui` (retried for 30 s), types X
  keysyms and takes screenshots over RFB 3.8. The VNC server has no password,
  so after each connection the tool reads `/proc/net/tcp` and
  `/proc/net/tcp6`: a listener on the port that is not loopback (for example
  `0.0.0.0` or `::`) is a FAIL unless `--allow-nonlocal-vnc` accepts it on a
  trusted network, and the note then says so. The VM counts as on while
  `vmrun list` names its VMX (the same file, however spelt) or the lock
  directory `ciukios.vmx.lck` exists. After the installation the tool waits
  until both are gone, sets `ide1:0.startConnected = "FALSE"` in its copy
  (matched without regard to case), reads it back, and checks it again
  before each installed boot.
- QEMU: the package launcher `release_stable.qemu_launchers()[0]` runs in its
  own folder with the blank disk `ciukios.qcow2` (4 GiB, `compat=1.1`) under
  `systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0`. The tool
  adds `-display none -no-shutdown -serial file:serial.log -qmp unix:...`,
  and `-cdrom <ISO> -boot d` on the Setup boot only; the installed boots use
  the launcher's own `-boot c` and empty CD drive. Keys go through QMP
  `input-send-event`, as the runner sends them.

Input is the runner's page sequence, imported from
`scripts/test/setup_install.py` `steps()` (default variant, the `install`,
`firstboot` and `persisted` phases), with the runner's forbidden lines and
the fixture account `isotester`. Every key is the same physical key on the
three hypervisors: PS/2 set-1 make and break codes, X keysyms that VMware's
`us` keymap (`/usr/lib/vmware/vnckeymap/us`) maps to those codes, or QEMU
key codes.

- `cd-boot` (15-minute bound): `SELECT_READY`, `N`, the kernel banner, every
  `serial_contains` line of `tests/suites/f9-setup-real.json` and none of its
  `serial_absent` lines (judged by the runner's `setup_cd.Parser`), the
  `welcome.png` screenshot, a hard power off, and `qemu-img map` proving that
  every extent of the blank VDI, VMDK or qcow2 still reads as zero (the
  method of `setup_cd.verify_disk`).
- `cd-install` (120-minute bound): the same Setup checks at the Welcome page,
  every Setup page to `status=complete`, the write-behind drained
  (`quiesce.Drain`, as the runner waits before its quit), a hard power off,
  the CD detached, then two cold boots of the disk alone, each through the
  typed logon to the installed desktop (uid 1000, group 544) and `shutdown /s
  /t 0` to a guest power off. Screenshots: `welcome`, `summary`, `completion`,
  `installed-boot1`, `installed-boot2`. A `[storage] write fault` line in any
  boot, or a `[scandisk] start` line in the second cold boot (it follows the
  first one's clean shutdown), is a forbidden line.

Every wait has the step's timeout from `steps()` and the gate's bound; a
timeout, a forbidden line, a second loader start in one power-on, an
unexpected power off or a fixture password on the serial line is a FAIL. The
Welcome text mask of `tests/suites/fixtures/setup-welcome.json` is computed
on `welcome.png` and reported as an observation only (the gate criterion is
the screenshot); a mismatch is flagged `REVIEW welcome.png` in the note.
`report.json` also records the order in which the Setup lines arrived: the
runner's oracle does not require the suite's listing order, and the real
Setup prints them in another order.

Sources:

- RFB: [RFC 6143](https://www.rfc-editor.org/rfc/rfc6143) sections 7.1.1–7.1.3
  (version 3.8, security types, SecurityResult also after None, 7.2.1), 7.3
  (ClientInit, ServerInit), 7.5.1–7.5.4 (SetPixelFormat, SetEncodings,
  FramebufferUpdateRequest, KeyEvent with X keysyms), 7.6 (FramebufferUpdate,
  SetColorMapEntries, Bell, ServerCutText), 7.7.1 (Raw) and the DesktopSize
  pseudo-encoding (-223).
- VirtualBox 7.2: [VBoxManage controlvm](https://www.virtualbox.org/manual/topics/vboxmanage.html#vboxmanage-controlvm)
  (`keyboardputscancode` refers to Brouwer's scancode table; `screenshotpng`;
  `poweroff` "has the same effect ... as pulling the power cable"), and the
  manual sources at tag v7.2.4:
  [startvm](https://raw.githubusercontent.com/VirtualBox/virtualbox/v7.2.4/doc/manual/en_US/man_VBoxManage-startvm.xml)
  (headless: "Starts a VM for remote display only"),
  [unregistervm](https://raw.githubusercontent.com/VirtualBox/virtualbox/v7.2.4/doc/manual/en_US/man_VBoxManage-unregistervm.xml)
  (`--delete` removes hard disks, saved states, settings and logs; DVD images
  only with `--delete-all` and only inside the VM folder),
  [storageattach](https://raw.githubusercontent.com/VirtualBox/virtualbox/v7.2.4/doc/manual/en_US/man_VBoxManage-storageattach.xml)
  (`emptydrive`: a removable drive with no medium) and
  [showvminfo](https://raw.githubusercontent.com/VirtualBox/virtualbox/v7.2.4/doc/manual/en_US/man_VBoxManage-showvminfo.xml)
  (`--machinereadable`; the `VMState` values are not documented there).
  The source at the same tag gives them:
  [VBoxManageInfo.cpp](https://raw.githubusercontent.com/VirtualBox/virtualbox/v7.2.4/src/VBox/Frontends/VBoxManage/VBoxManageInfo.cpp)
  `machineStateToName()` (short names `poweroff`, `saved`, `aborted`,
  `aborted-saved`; `MachineState_Stuck` is `gurumeditation`; there is no
  `stuck`) and `showVMInfo()`, which prints `SessionName` only while
  `SessionState != SessionState_Unlocked`;
  [MachineImpl.cpp](https://raw.githubusercontent.com/VirtualBox/virtualbox/v7.2.4/src/VBox/Main/src-server/MachineImpl.cpp)
  `Machine::lockMachine()` refuses a locked or unlocking session with
  `VBOX_E_INVALID_OBJECT_STATE` "The machine '%s' is already locked for a
  session (or being unlocked)".
- Scancodes: A. Brouwer, [Keyboard scancodes](https://aeb.win.tue.nl/linux/kbd/scancodes-1.html),
  section 1 (translated set 2, i.e. set-1 codes; break = make + 0x80; the e0
  keys; Windows keys e0 5b/e0 5c, Menu e0 5d; PrtSc and Pause sequences).
- VMware Workstation Pro 17: [Specify a Language Keyboard Map for VNC Clients](https://techdocs.broadcom.com/us/en/vmware-cis/desktop-hypervisors/workstation-pro/17-0/using-vmware-workstation-pro/configuring-and-managing-virtual-machines/configure-a-virtual-machine-as-a-vnc-server/specify-a-language-keyboard-map-for-vnc-clients.html)
  (`RemoteDisplay.vnc.enabled`, `.port`, `.keyMap`; the US101 map by
  default; key maps in `/usr/lib/vmware/vnckeymap`),
  [Configure a Virtual Machine as a VNC Server](https://techdocs.broadcom.com/us/en/vmware-cis/desktop-hypervisors/workstation-pro/17-0/using-vmware-workstation-pro/configuring-and-managing-virtual-machines/configure-a-virtual-machine-as-a-vnc-server.html)
  (the password is optional) and
  [Syntax of vmrun Commands](https://techdocs.broadcom.com/us/en/vmware-cis/desktop-hypervisors/workstation-pro/17-0/using-vmware-workstation-pro/using-the-vmrun-command-to-control-virtual-machines/running-vmrun-commands/syntax-of-vmrun-commands.html)
  (`start ... nogui`, `stop ... hard`, `list`; `captureScreen` needs a guest
  login, so screenshots use RFB). `RemoteDisplay.vnc.ip` is not on those
  pages; it is one of the `RemoteDisplay.vnc.*` keys in the installed
  `vmware-vmx` binary, so the tool checks the address the listener actually
  bound. `msg.autoAnswer = TRUE`: Fusion Pro 13
  [Deactivate Dialog Boxes](https://techdocs.broadcom.com/us/en/vmware-cis/desktop-hypervisors/fusion-pro/13-0/using-vmware-fusion/using-the-vmrun-command-to-control-virtual-machines/running-vmrun-commands/disabling-dialog-boxes.html)
  ("vmrun ... might time out and fail ... on a virtual machine that requires
  user input through a dialog box") and Broadcom KB
  [313891](https://knowledge.broadcom.com/external/article/313891/linux-virtual-machine-including-vcenter.html);
  the Workstation 6 manual adds that the default answer is chosen. Lock
  files: Workstation Pro 17, "Using Lock Files to Prevent Consistency
  Problems on Virtual Hard Disks"
  ([docs.vmware.com GUID-82154846](https://docs.vmware.com/en/VMware-Workstation-Pro/17/com.vmware.ws.using.doc/GUID-82154846-411F-4BA9-A18A-23B61BD4F9A2.html),
  now only in the Internet Archive: "A locking subdirectory and lock file are
  created for .vmdk files, .vmx files, and .vmem files"; "When a virtual
  machine powers off, it removes the locking subdirectories and the lock
  files"), Broadcom KB
  [340620](https://knowledge.broadcom.com/external/article/340620/investigating-hosted-virtual-machine-loc.html)
  ("The existence of a lock file indicates ... the associated virtual machine
  is powered on") and KB [345489](https://knowledge.broadcom.com/external/article/345489)
  ("The virtual machine actively writes to its .vmx file. Never edit this
  file while its virtual machine is running"). No VMware source says whether
  `.vmx` key names are case-insensitive, so the tool writes the documented
  spelling and only matches without regard to case.
- Listeners: Linux `net/ipv4/tcp_ipv4.c` `get_tcp4_sock()` and
  [`net/ipv6/tcp_ipv6.c`](https://github.com/torvalds/linux/blob/master/net/ipv6/tcp_ipv6.c)
  `get_tcp6_sock()` print each 32-bit address word with `%08X` in host byte
  order and the state as `%02X` (`0A` is `TCP_LISTEN`).
- Signals: [POSIX.1-2024 Signal Concepts](https://pubs.opengroup.org/onlinepubs/9799919799/functions/V2_chap02.html)
  ("Setting a signal action to SIG_IGN for a signal that is pending shall
  cause the pending signal to be discarded, whether or not it is blocked");
  [Python `signal`](https://docs.python.org/3/library/signal.html) (handlers
  run in the main thread between bytecode instructions). The tool blocks the
  three signals first, so the VBoxManage, vmrun and QEMU calls of the cleanup
  inherit the mask, then sets them to `SIG_IGN`.
- QEMU: [invocation](https://www.qemu.org/docs/master/system/invocation.html)
  (`-boot order=/once=`, `-no-shutdown`, `-serial file:`, `-qmp`);
  in [`system/vl.c`](https://gitlab.com/qemu-project/qemu/-/blob/master/system/vl.c)
  `-boot` goes through `machine_parse_property_opt()`: `keyval_parse()`, then
  `machine_merge_property()`, which merges it into the machine options with
  `keyval_merge()`. In [`util/keyval.c`](https://gitlab.com/qemu-project/qemu/-/blob/master/util/keyval.c),
  "for scalar values, @merged wins", so the appended `-boot d` replaces the
  launcher's `-boot c` for the Setup boot; [QMP reference](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
  (`input-send-event`, `screendump`, `query-status`, `quit`, `SHUTDOWN`).
- The blank-disk method was checked with qemu-img 11.1.4 on host-made VDI,
  monolithicSparse VMDK and qcow2 files: one zero extent when blank, a data
  extent after a 64 KiB write.

Host tests (fakes only, no VM): `nice -n 19 python3 -m unittest tests.host.test_vm_qualify -v`.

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
