# fx-cxf4ntfs: f4 NTFS media expectations after NTFS write integration

Directive: [fx-cxf4ntfs](../directives/fx-cxf4ntfs.md).
The historical `f4:ntfs-ro` selector is retained. It now tests the mounted
volume's actual contract rather than requiring every NTFS disk to be read-only.

Primary sources checked:

- [Linux v6.12 ntfs3 super.c](https://github.com/torvalds/linux/blob/v6.12/fs/ntfs3/super.c),
  `ntfs_fill_super` and `ntfs_fs_reconfigure`: pending replay and an unforced
  dirty volume prevent writable activation. This research checked v6.12;
  the v6.12.118 tag used by the earlier engine audit was unavailable through
  the web reader, so byte identity with that later stable tag is not claimed.
- [ntfs-3g 2026.9.28 volume.c](https://github.com/tuxera/ntfs-3g/blob/2026.9.28/libntfs-3g/volume.c),
  hibernation / fast-restart and logfile checks: unsafe state cannot become
  writable without the explicit recovery policies of that implementation.
- [ntfs-3g ntfsfix.c](https://github.com/tuxera/ntfs-3g/blob/2026.9.28/ntfsprogs/ntfsfix.c),
  no-action checking is distinct from repair. The runner invokes only
  `ntfsfix -n` and `ntfsresize --check -f`; no repair makes a test pass.
- [Microsoft FILE_RECORD_SEGMENT_HEADER](https://learn.microsoft.com/en-us/windows/win32/devnotes/file-record-segment-header):
  MFT in-use flags, sequence-qualified references and multisector protection
  are among the existing independent `tests/host/ntfs_chkdsk.py` checks.

Compared with `ntfs_fs.c:mount_ntfs`, the existing engine contract
([fx-bc-ntfsw](fx-bc-ntfsw.md), VFS integration, as amended by
[fx-ntfswrite](fx-ntfswrite.md)) requires:

| Fixture, on both qemu-t23 and qemu-desktop-2002 | Expected mode | Evidence |
| --- | --- | --- |
| clean, fragmented, names, compressed | read-write, qualified durable device | successful mutations and independent persistent read-back |
| dirty, with a safe journal and no hibernation | read-only, reason `ntfs_dirty` | every mutation EROFS, identical bytes and zero block writes/flushes |
| hibernated | mount refused, `ntfs_hibernated` / EUCLEAN | absent letter, no entries, identical bytes and zero block writes/flushes |

No mount eligibility policy is changed here. Unsupported volumes and devices
without qualified flushes retain the adapter's read-only/refusal policy.

The writable helper uses disposable root names: `CIUKIRW.TMP` is created,
opened with truncation, written with a known payload plus a tail, shortened,
given hidden/archive attributes and explicit DOS timestamps, then renamed
to `CIUKIRW.DAT`. A second temporary file is created/deleted; a directory is
created/removed. Exclusive creation of the existing name must still return
EEXIST. Writing/truncating through a read-only handle on a writable volume
still requires EACCES. The final volume contains precisely the original fixture tree plus
`CIUKIRW.DAT` with `CiukiOS NTFS writable fixture.\n`. The probe records the
intended timestamps converted to UTC before mutation; the host reads them
independently from `$STANDARD_INFORMATION`, allowing the configured timezone.

Before mutations, counted NTFS writes and flushes must both be zero. Both
enumeration cycles retain independent name, content, unsupported-status and
omitted-name checks; cycle two adds the declared output file. Peer disk,
busy unmount, letter removal, generation and cwd expiry checks remain.
Writable cases require positive device writes/flushes and cache writes.
The runner checks QMP writes/bytes/flushes, the disk prefix, all original
listings/content, the exact added file and its metadata, `ntfsfix -n`,
`ntfsresize --check -f`, and the existing independent chkdsk-style checker
(both problems and minor differences must be empty). Temporary extracted
volumes are removed even if checking fails.

The fixture normalizer also aligns each regular file's `$FILE_NAME` real
size with its unnamed `$DATA` size, including names in extension records.
[ntfs-3g 2026.9.28 inode.c](https://github.com/tuxera/ntfs-3g/blob/2026.9.28/libntfs-3g/inode.c),
`ntfs_inode_sync_file_name`, updates the index's real size but only the
record's allocated size. Previously these tool-created inputs already had
minor duplicated-information differences before the guest ran. Normalizing
inputs makes the zero-problems/zero-minor requirement meaningful without
suppressing any checker finding. It changes input metadata only, before the
manifest/hash is made; there is no post-run normalization or repair.

Host verification and the lead's twelve-case rerun list are recorded in
`build/codex/cxf4ntfs-report.md`. QEMU and image builds belong to the lead.

Host results: 17 read-path tests and 9 NTFS runner/oracle tests passed;
the six-fixture shared mutation/checker test passed under the write-path
script's existing sanitizer policy. The probe compiled with production i686
flags and the 4096-byte frame guard. The generic runner passed 91 tests
(four existing build/private-fixture prerequisite skips); its new NTFS
checker-routing regression passed separately, and record-scope checks passed.
The complete write-engine suite and five existing write-path tests remain
blocked by LeakSanitizer's fatal ptrace/ptrace_scope error in this sandbox.
Leak detection on that harness was kept enabled. Full green suite evidence
therefore still requires the lead's rerun with working LeakSanitizer.
