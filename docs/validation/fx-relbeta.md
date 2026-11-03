# Beta edition packaging

The DOS capacity limit and single-tag publication decision below are superseded
by [fx-relbeta2](fx-relbeta2.md) and the current [release procedure](../release-process.md).
The original packaging audits and payload guards continue to apply.

The owner-approved release variant in `docs/directives/fx-relbeta.md` adds the
twenty calibrated DOS installations to a separate copy of the canonical disk.
The base build, Setup CD and acceptance input remain canonical. Packaging
requires both disk hashes, one clean source commit and one owner approval record.
No publication approval is granted by this document.

Research and implementation decisions:

- [SemVer 2.0.0, sections 9–11](https://semver.org/spec/v2.0.0.html): keep one
  version/tag, `v1.0.0-beta.1`. Edition names belong to asset groups; separate
  edition prerelease identifiers would introduce artificial version ordering.
  Such identifiers are syntactically valid SemVer, but are not parallel editions
  of the same version. The lead confirms the single-tag scheme before publishing.
- [GitHub CLI release create](https://cli.github.com/manual/gh_release_create):
  one release accepts multiple assets, an explicit target commit, notes file and
  prerelease flag. Each edition gets its own notes, sources, notices and checksums;
  a common notes file and checksum inventory cover the complete release.
  Offline previews retain the existing prohibition on network calls.
- [GNU mtools manual](https://www.gnu.org/software/mtools/manual/mtools.html),
  sections 2.2, 4.8 and 4.10: use explicit image offsets, binary copies (no text
  conversion), byte readback through standard output, and a full FAT free-space
  scan for capacity. Do not infer available space from compressed archive sizes.
- [Wine 10.0 LGPL 2.1, sections 4 and 6](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/COPYING.LIB):
  retain the existing corresponding-source checks and carry the audited sources
  and notices with every edition, including VM packages made only from Base.
- Windows 98 Resource Kit, chapter 25, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_2.htm`, “Installing
  Applications Locally”: installation persists files, Programs-menu shortcuts
  and removal information. CiukiOS uses its existing CIUKLNK3 records and
  Add/Remove inventory, rather than introducing a second registration format.
  The copyrighted Resource Kit text is not redistributed.

The pinned installed trees total 149,527,048 bytes before filesystem overhead.
This is larger than the current DOS Box's 128 MiB managed C: disk. The outer
image remains 512 MiB with its existing FAT32 layout. Any change to the nested
DOS geometry requires a separate runtime decision; packaging must never silently
enlarge it or replace the calibrated installations with extracted approximations.

The builder installs exact trees under `C:\GAME\<target>` in a private
copy of `UNIFIED.IMG`, updates its sidecar digest, and emits CIUKLNK3 Games links
to `/Programs/dosbox`. Existing DOSC inventory supplies Add/Remove registration;
its existing removal transaction deletes a title and its shortcut. Canonical
inputs and unrelated outer payloads remain unchanged. Small host fixtures cover
this route, including production Add/Remove code.

**Full twenty-title build currently blocked:** the files alone exceed the
entire nested disk. The tool measures actual FAT free bytes, accounts for
cluster/directory overhead and refuses before installing a file. Proposed
follow-up: a Games-only larger DOS volume (likely 256 MiB, subject to measuring
the complete base and FAT overhead), with corresponding VMM geometry/overlay
contracts separately reviewed and host-tested. This directive does not authorize
silently changing the runtime's fixed geometry. The lead must also measure free
space in the 512 MiB outer Base image. No production build or resize was attempted.
A first-use copy design changes installation/removal semantics and needs an
explicit lead decision.

Host verification and the outstanding lead build/qualification steps are recorded
in `build/codex/fx-relbeta-report.md`. Host fixtures are not release-image or guest
runtime qualification.
