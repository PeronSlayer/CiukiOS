# Directory growth interrupted between FAT mirrors

Research and implementation decision (2026-11-14).

Primary sources checked before implementation:

- [Microsoft FAT 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  BPB_ExtFlags (p. 12), FSInfo (p. 21), directory representation (pp. 23–25):
  bit 7 selects mirrored versus active-only FAT32 operation; directory size
  is zero and its chain defines its extent. A zero entry ends enumeration.
  FSInfo supplies advisory allocation hints, never ownership evidence.
- Owner's Windows 98 Resource Kit, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc10_6.htm`
  (VCACHE) and `wrkc10_7.htm` (VFAT): cache acceptance and later lazy writes
  are supported. These chapters do not specify a crash recovery algorithm.

Repository comparison: `grow_directory()` allocates an EOC cluster, zeroes it,
then changes the live tail in each mirror. A barrier after those changes cannot
prevent a cut between them. `scan_chain()` previously rejected every directory
mirror mismatch. The f0-42 C2 contract requires operation-specific barriers;
the existing private DOS journal is not a physical-volume recovery record.
The compaction redo file cannot bootstrap arbitrary directory growth without
itself allocating root directory entries.

The chosen intent uses one sector of the new cluster, with no reserved BPB or
FSInfo fields and no extra file or allocation. Its first directory entry is
zero; the record occupies bytes beyond that terminator. It binds the volume
geometry/serial, directory head, old tail/EOC and new cluster, with a CRC32.
All other bytes of the cluster remain zero. This is CiukiOS recovery metadata,
not a claim about Windows 98 internals.

Publication is detached allocation → zero data and intent → barrier → both live
FAT links → barrier → zero the intent → barrier → ordinary LFN/alias publication
and FSInfo. No user entry is written while a live mirror change lacks its
durability barrier. A cut before the live link leaves only reclaimable orphans.

A directory EOC/link disagreement is accepted only with that exact intent, an
EOC in every new-cluster FAT entry, and an otherwise empty cluster. The full
existing bounded ownership scan includes that cluster even when the active
mirror still ends at the old tail. Only after the complete volume proof can
repair finish both links, flush, and clear the intent. Corrupt or absent
intents, visible data, unrelated mismatches, cycles and crosslinks retain the
read-only gate. Active-only FAT32 and split live FAT12 links retain their gates.
Recovery itself uses the same intent and barriers, so a second cut is retryable.
If a caller retries a cancelled durability wait without remounting, slot
allocation recognizes a remaining exact intent at a cluster boundary. It
re-publishes the live link under its own barrier before removing that intent;
accepted cached links alone never authorize erasing the recovery proof.

Large fixed volumes also have the independent resumable proof in
`fat_census.inc`. It validates the intent header, both target EOCs and zero
data in separate turns. Each data turn reads at most twice the caller's FAT
window budget, including clusters larger than a window. The post-proof repair
walks every directory chain, even when its old terminator hides the tail;
mirror publication and intent removal have separate barriers/turns. Reclaim
then repeats the established ownership walk. The synchronous and background
paths share target/header validation and accept either persisted mirror.

Intent sector layout (all unlisted bytes are zero; little-endian fields):

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 32 | Zero directory terminator entry |
| 32 | 8 | `CDGROW1` including trailing NUL |
| 40 | 4 | Version 1 |
| 44 | 4 | Volume serial |
| 48 | 4 | Cluster count |
| 52 | 4 | FAT sectors per copy |
| 56 | 4 | Directory head |
| 60 | 4 | Previous tail |
| 64 | 4 | New cluster |
| 68 | 4 | Previous EOC value |
| 72 | 4 | FAT type |
| 76 | 4 | Sectors per cluster |
| 80 | 4 | First data sector |
| 84 | 4 | Reserved sectors |
| 88 | 4 | FAT copy count |
| 508 | 4 | CRC32 of bytes 0–507 |

This transient record is understood by the new writer/recovery code. An older
image's directory mismatch without an intent remains unprovable and read-only.
Sector atomicity remains the storage contract's premise; CRC checks do not
claim protection against arbitrary forged metadata or undetectable torn writes.

Verification and exact commands are recorded in
`build/codex/fx-fatdirgrowth-report.md` in the implementer's worktree.
