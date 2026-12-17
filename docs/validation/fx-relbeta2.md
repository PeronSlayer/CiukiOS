# Managed DOS disk capacity and three-release publication

## Research and implementation contract

The [Microsoft FAT specification, sections 3.1 and 3.5](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf)
defines volume size through the BPB and distinguishes FAT16 by its data cluster
count (4085 through 65524), rather than the filesystem name string. Validate
sector size, cluster size, metadata bounds and FAT entry capacity before use.

The Windows 98 Resource Kit, chapter 10, `wrkc10_2.htm` and `wrkc10_5.htm`
(consulted in the owner's read-only `build/rskt` extraction), documents FAT16
partitions up to 2 GB and the MS-DOS 7.1 generation's FAT32 support, up to
approximately 2 TB. This is Windows 9x DOS behavior, not NTVDM behavior.
[Microsoft's filesystem overview](https://learn.microsoft.com/en-us/troubleshoot/windows-client/backup-and-storage/fat-hpfs-and-ntfs-file-systems)
also records the MS-DOS FAT16 2 GB limit.

[FreeDOS kernel documentation](https://kernel.fdos.org/) distinguishes FAT16
and FAT32 builds. Its [disk initialization source](https://github.com/FDOS/kernel/blob/master/kernel/initdisk.c)
explains CHS versus LBA access and the 1024-cylinder boundary. CiukiDOS is built
with `XFAT=32` (`scripts/unified_dos.py`), but the existing boot template and
managed volume recipe are FAT16. This change retains that recipe and its BIOS
translation of 16 heads and 63 sectors per track. Its managed disk maximum is
therefore 1024 * 16 * 63 sectors = 504 MiB, below FAT16's format limit. FAT32
managed boot media and different BIOS translations require separate qualification.

Repository comparison: the canonical recipe uses an MBR and a FAT16 partition
at LBA 63, with a BPB declaring the full partition length even when unused
trailing zero sectors are omitted. Base keeps exactly this layout and 128 MiB
logical capacity. Runtime capacity must follow the validated BPB/partition;
physical file length may be smaller only after all volume metadata is present.
Read caches and guest memory quotas remain bounded independently of disk size.

The persistent-save host fixture must make the same distinction between stored
sectors and logical BPB capacity. Its provider bypasses production disk opening;
setting both capacities to the Base file length incorrectly truncates sparse
test volumes. The default fixture has only 8,192 logical sectors, so a buffer
fill starting at LBA 8,000 reaches the disk boundary after 192 writes, before
the journal's 3,520-sector admission limit. The buffer-pressure, cached snapshot
and slice-retry cases use the existing sparse 64 MiB FAT16 fixture instead.
Derive its provider capacity from BPB_TotSec16/BPB_TotSec32, as specified in
Microsoft FAT section 3.1, without changing journal limits, error expectations
or replay assertions. A regression covers the full 4 MiB and sparse 64 MiB
fixtures, zero-tail reads, last-sector write/commit/replay and rejection just
beyond the logical boundary without journal mutation.

Games grows a private copy to a 256 MiB managed disk and measures outer-disk
capacity from the copied Base allocation plus replacement payloads and free
space. The twenty pinned installed trees total 149,527,048 logical bytes;
allocation rounding, directories and save headroom also count. Setup remains
Base only. Neither approved Base input is modified.
The outer filesystem retains the Base volume serial, boot code, reserved
records and copied file attributes. Recursive `mcopy` exports/imports use time
and attribute options from the upstream mtools manual; DOS-only flags lost by
the host round trip are restored from the approved Base payload records.
The builder checks remaining outer free space as well
as the DOS save-space reserve after seeding.

For native-layout Games variants, the Base manifest's placement covers only
Base payloads. New Games shortcuts and notices use
`scripts/native_layout_image.py:place`, the same placer called by the canonical
builder's `plan`, with `build_image.is_native_elf` for native executable
classification. Recorded Base placements remain authoritative for replacements.
The Games manifest extends `native_layout.placement` while keeping payload paths
logical; final payload readback uses the complete physical map. The original
`NATIVE.LAY` remains valid because Games shortcuts and notices resolve through
its existing machine views (`native_layout_views.marker_views` / `resolve`).
Missing physical parents are created in ancestor order after checking each
with `mdir`: the [upstream GNU mtools `mmd` manual](https://www.gnu.org/software/mtools/manual/html_node/mmd.html)
specifies an error for an already existing directory. Host evidence includes a
native Base with neither Games file nor its immediate parent directories.
`tests/host/fs/games_native_test.c` probes the unchanged Base marker with the
production code and verifies that logical and physical opens reach the same
FAT entries and that logical reads match the original shortcut/notice inputs.

Publication prepares Base, Games and VM together, then publishes three tags
for one SemVer identity. Every release has its own checksums, notices and the
shared corresponding sources. Offline dry runs retain all existing audits.

## Capacity measurement

The existing read-only reference image in the lead tree has SHA-256
`7c01ad465503f9ab8401f3c0e412eb85007b869bf5bc97b9319e1b2f6127bfd0`.
Its manifest lists 383,101,059 payload bytes, including a 54,607,872-byte
UNIFIED.IMG; mtools reports 142,528,512 free bytes. With a 256 MiB replacement
C:, metadata and the 64 MiB outer reserve, the conservative sizing formula
selects a 704 MiB outer disk before any additional title notices and links.
This is a historical input measurement, not a build or qualification of the
changed source. The lead's new clean Base is measured again by the builder.

## Verification

Exact host commands, results and remaining lead qualification are recorded in
`build/codex/fx-relbeta2-report.md`. Synthetic host volumes are not boot evidence.
After the fixture geometry correction, the persistent-save suite completes all
59 functional PASS checks, including its original pressure, repair-reserve,
snapshot, slice-admission, replay and independent FAT consistency assertions.
The DOS VM run completes all 20 groups (13 green, seven failing only during
LeakSanitizer exit scans). Sandbox ptrace restrictions prevent the affected
sanitizer scans from completing; the full kernel script stops at the COM test
for that same reason. These are not fully green host qualifications; the lead
must rerun the affected suites with normal LeakSanitizer support.

## Follow-up: H57 regression and the remaining 128 MiB bounds

H57 (`tests/host/dos/run_unified_file.sh --deice`) failed on this branch in
five groups (pakread, space, notifications, progress, growing-files) with
`missing H56 CPU`: the CPU harness aborted before printing its CPU line.
Its logs show the assertion in `tests/host/dos/durability_provider.c`, which
expected a superfloppy BPB at LBA 0. The H57 DOSPERF base (`BASE.IMG`) is the
recipe's partitioned layout (MBR, FAT16 at LBA 63, from
`tests/host/dos/unified_binding.py` `disk()` and the FreeDOS boot sector with
63 hidden sectors and 16/63 CHS from `scripts/dos_conformance.py`). The
production validator already accepted that layout; the fixture's private
copy of the geometry parser did not. Root cause: a test provider that
bypasses `dosvm_disk_open_step` re-implemented the geometry decision with a
subset of the production layouts.

A regression for that defect (128 and 256 MiB partitioned bases through the
same provider, last-sector I/O) then exposed the same class in production:
the 128 MiB bound was still compiled into the persistent journal and its
managers.

- `dos_save` (every title's and the desktop DOS Box's writable C:) refused
  every sector from LBA 262,144 on with `-FS_EINVAL`, reads included
  (`dos_save_read` runs before the base read). In the Games edition any file
  or FAT sector in the upper half of its 256 MiB C: was unreadable in every
  persistent session.
- The save manager (`dosvm_saves.c`) and the title manager
  (`dosvm_titles.c`) refused a base file over 128 MiB with `-FS_EIO`, and the
  title view (`dos_titles.c`) and save export presented a 128 MiB device.

Decisions:

1. One layout parser, `dos_save_base_layout()` in `dos_save.c`: superfloppy
   or the single primary FAT16 partition (types 04h, 06h, 0Eh), BPB at its
   start, BPB_TotSec16 or BPB_TotSec32 (Microsoft FAT specification section
   3.1), partition length equal to the BPB total, stored sectors never past
   the logical end. The VM (`dosvm_disk_base_geometry`), the title view, the
   title and save managers and the host provider fixture use it. The VM adds
   its BIOS-geometry (16 heads, 63 sectors, hidden sectors equal to the
   partition start) and FAT16 cluster-count checks (section 3.5) on top, as
   before. The fixture now runs the complete production validator for
   partitioned bases and the production parser for its synthetic
   superfloppies, whose 4-head/32-sector BPBs the VM refuses.
2. A journal's sector space is `dos_save_space(disk) = max(262,144, disk
   sectors)`, recorded in its header word (offset 20), which held the fixed
   value 262,144 before. Base (exactly 262,144 sectors) and every smaller disk
   keep byte-identical journals, so existing users' saves and desktop C:
   journals stay valid. A Games edition journal records 524,288. The index
   directory covers `DOS_SAVE_MAX_SECTORS` = 1024 x 16 x 63 sectors (the
   504 MiB limit decided above; a static assertion ties it to
   `DOSVM_MAX_SECTORS`). That adds 752 pointers (3,008 bytes on i686) to
   `struct dos_save`; index pages are still allocated per touched
   1024-sector range and charged to the VM commitment.
3. The desktop DOS Box bound stays fx-dosc's one 1 KiB record per private-disk
   sector: `sectors x 1024`, exactly `DOS_SAVE_DESKTOP_QUOTA` (256 MiB) on Base,
   512 MiB on the Games edition. Title journals keep `DOS_SAVE_QUOTA` (64 MiB).
   This is the only quota that changes, and only above 128 MiB.
4. The title view checks that an open journal's space equals its base's
   space (`-FS_EIO` otherwise) and mounts the partition with the view sized to
   that space. The save export hashes the base first, then reads its layout
   (the layout reads move the handle).

Windows 98 behaviour for comparison, as the directive states it: a Windows
9x V86 DOS box writes the real disk and sees all of it (NTVDM is not
involved). The CiukiDOS C: is a private image with a journal overlay, so the
journal must cover the whole image for the same behaviour.

Tests added: `partitioned_provider_test` (persistent saves: 128 and 256 MiB
partitioned bases, provider capacity, zero tail, last-sector write and
read-back, refusal past the end; it aborts on the old fixture with the H57
assertion and fails with `-22` at LBA 524,287 on the old journal) and a
256 MiB case in `tests/host/dosvm_desktop_c_test.inc` that opens the desktop
C: through production `dosvm_create`, checks the journal space and quota,
writes and reads LBA 262,144 and 524,287 and refuses 524,288.

## Review follow-up: edition refs, CHS endpoints and large-disk replay

[Git's `for-each-ref` matching rules](https://git-scm.com/docs/git-for-each-ref#Documentation/git-for-each-ref.txt-ltpatternsgt)
match a literal ref completely or through a slash, not through an arbitrary
suffix. Query the Base, Games and VM refs explicitly in the local collision
check; the existing remote matching-ref query and exact collision comparison
remain. A regression creates isolated local refs to an existing source object
and invokes real Git discovery with each edition tag present alone. Nearby
version/edition prefixes must not collide. No source-worktree refs change.

[FreeDOS's partition scanner](https://github.com/FDOS/kernel/blob/master/kernel/initdisk.c),
`ConvCHSToIntern`, `is_suspect` and `ScanForPrimaryPartitions`, decodes the
partition CHS endpoints and compares them with the translated starting LBA
and inclusive ending LBA. The pinned K2043 `kernel/initdisk.c` inside
`third_party/freedos/unified/kernel-2043-sources.zip` has the same checks.
Keeping Base's end CHS after growing the LBA count
produces a suspect partition. Recompute both endpoints with the existing
16-head/63-sector translation when rebuilding a partitioned private copy.
No saturation is needed within the existing 504 MiB limit. At 128, 256 and
504 MiB the last-sector CHS triples (cylinder, head, sector) are respectively
(260, 1, 1), (520, 2, 2) and (1023, 15, 63). Tests decode the packed cylinder
bits, compare CHS with LBA, preserve bootstrap/type/unused entries and verify
file readback; unchanged capacity preserves the entire fixture MBR.

The production-provider regression now seals and reopens the last-sector
write on both 128 and 256 MiB partitioned volumes. An additional 256 MiB
fixture stores the full base file and places title directories, a program
and a save above LBA 262144. It commits and reopens upper-half file data and
the last sector in both a title journal and the desktop journal, discarding
the outer VFS and cache before reopening, then calls
the production `dosvm_game_data(SAVE_EXPORT)`, `dosvm_titles_list` and
`dosvm_titles_remove` paths. Reopening after removal checks the freed high
clusters and filesystem view, unrelated content and the unchanged base.
This covers both the former file-size guard and the former journal/view
sector bound. These are host fixtures, not boot or hardware evidence.

The capacity decisions above remain consistent with Microsoft FAT sections
3.1/3.5, the FreeDOS FAT16/FAT32 build distinction and Windows 98 Resource Kit
chapter 10 (`wrkc10_2.htm`, FAT32 capabilities; `wrkc10_5.htm`, Fdisk's FAT16
2 GB limit), rechecked for this follow-up. Exact commands and sanitizer
outcomes are recorded in `build/codex/fx-relbeta3-report.md`.
