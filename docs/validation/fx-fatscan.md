# fx-fatscan validation: the free-cluster search of a FAT write

Directive: `docs/directives/fx-fatscan.md` (in git history). Implemented on 2026-11-01 in `wt/fx-fatscan`
(from `wt/beta-img8`, `1e349e267`).

## Evidence

T23 trial of img8 (`712f000a`, installed from the Setup ISO), the fx-q3io records of the
Quake III Demo setup (`Q3ADemo.exe`, about 14 KB per `WriteFile`, 33 records):

```
[win32] write-cost bytes=14092 ms=262 kernel_ms=196 blocked_ms=40 samples=196 switches=257
[win32] write-cost-us-fat tx=93 scan=243444 data=189 publish=349 barrier=16460 meta=454 post=5 guard=400
[win32] write-cost-ticks scan=195 (of 196 samples)
[win32] write-cost-cache lookups=12274 ... barriers=4 barrier_bytes=19456
```

The `scan` phase is the preflight of `write_span` (`src/kernel/fs/fat.c`): `write_free` decoded
one FAT entry per `fat_get_cluster` (a cache lookup pair, a lock pair and a 512-byte copy) from
`v->next_free`. About 12,000 lookups per call means the search started some 11,500 used
entries before the first free cluster, on every call. That distance is the size of the
just-extracted `pak0.pk3` (11,439 clusters of 4 KiB).

## Sources

- **Microsoft FAT32 specification** (fatgen103, "FAT32 FSInfo Sector Structure"), as quoted in
  [NetBSD port-i386, 2000-07-03](https://mail-index.NetBSD.org/port-i386/2000/07/03/0015.html)
  and the FatFs field definition
  ([FSI_Nxt_Free](https://sysprogs.com/codescope/stm32/Libraries/FatFs/macros/FSI_Nxt_Free)):
  `FSI_Nxt_Free` (offset 492) "is a hint for the FAT driver. It indicates the cluster number at
  which the driver should start looking for free clusters ... Typically this value is set to
  the last cluster number that the driver allocated. If the value is 0xFFFFFFFF, then there is
  no hint and the driver should start looking at cluster 2." The specification gives the reason:
  a large FAT32 FAT makes a search from cluster 2 slow when the start of the FAT is allocated.
- **Linux** [fs/fat/fatent.c](https://github.com/torvalds/linux/blob/master/fs/fat/fatent.c):
  `fat_alloc_clusters()` starts at `sbi->prev_free + 1`, wraps to `FAT_START_ENT` at
  `max_cluster`, and sets `sbi->prev_free = entry` for each cluster it takes.
  `fat_free_clusters()` marks entries free and increments `free_clusters`. It never changes
  `prev_free`. `fat_count_free_clusters()` counts without touching it.
- **FreeDOS** [kernel/fatfs.c](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c):
  `find_fat_free()` scans from `dpb_xcluster`/`dpb_cluster`, wraps to 2, stores the found cluster
  as the new hint, and stores `UNKNCLUSTER` on a full disk. Unlike Linux,
  `wipe_out_clusters()` (delete, truncation, `O_TRUNC`) lowers the hint to a freed cluster that
  lies earlier. This was CiukiOS's behaviour before this change.
- **Windows 98**: the Resource Kit (chapter 10, `build/rskt/wrkc10_1.htm`, `wrkc10_2.htm`)
  describes FAT32 entries and cluster sizes, but not how VFAT searches for a free cluster.
  The published contract is the FSInfo hint above. This tree keeps that hint across mounts, so
  allocation stays amortised O(1) when the search starts where the last allocation ended. No
  undocumented VFAT behaviour is assumed.

## Cause

Two paths kept the hint about 11,500 entries behind the free space:

1. **A release lowered the hint.** `release_chain` and the shrink/unlink reclaim set
   `next_free` to any freed cluster below it, as FreeDOS does. A small file in a low hole that
   is rewritten (truncate, then write) lowers the hint to its hole, then takes the hole back.
   Every later write then walks from the hole's end over everything allocated after it.
2. **Busy claims, then a stale hint.** A transaction copies the hint into its view.
   `transaction_rebase` kept the view's own hint ("next_free stays ours"), and publication wrote
   it back without condition. Take a writer that claims clusters at a low hint and suspends its
   writer turn for device I/O. A write that runs meanwhile skips the claimed clusters as
   `-FS_EBUSY`, walks to the frontier and publishes a hint there. When the suspended writer
   publishes, it restores its own lower hint. A transaction that allocated nothing also
   published its view's stale copy.

In addition, the preflight, data and chain passes of a non-transaction write each walked
again from the hint, and every probe cost one cache lookup pair.

## Decisions

1. **`next_free` follows the FSInfo hint semantics** (`hint_advance`, `hint_further` in
   `fat.c`). An allocation advances it to just past the last cluster taken. The search wraps
   once at the end of the FAT. A release never lowers it (`release_chain`, `finish_mirrors`), as
   in Linux. A transaction publishes the hint only if it moved the hint itself. When both it and
   the volume moved, the one further along from the last exchange (cyclically) wins.
   `transaction_rebase` adopts the volume's hint unless its own allocations moved the view's.
   The hint is written to FSInfo as before: the next cluster to examine, which is the
   specification's "where to start looking".
2. **Claimed clusters do not pin the hint.** A writer that waited with claims advances only
   from its own preflight start, so it can never move the hint behind what others allocated
   meanwhile.
3. **One search per write.** The preflight keeps its first selection. The data and chain passes
   of a non-transaction write restart there, not at the hint. The transaction path keeps
   reusing its claims, as before. `write_free` and `allocate` decode entries from the held FAT
   sector (`link_next`, fx-q3io), so a FAT32 sector of 128 entries costs one fetch. The held
   copy is dropped after every claim (a claim may wait for other writers) and before every link
   the chain pass writes. Nothing is decoded from a copy older than a wait.
4. **No free-space summary.** After decisions 1–3 the model's installer write decodes 4–9
   entries and fetches 4–9 FAT sectors (table below). A full wrap of the trial volume's FAT
   (130,811 entries) now costs about 1,022 sector fetches, once per wrap. A per-sector "has
   free" bitmap would add census coupling and crash-consistency surface for no measured gain,
   so none is added.

**Unchanged:** the mount census and repair still rebuild the hint from the lowest free cluster
(`scan_census`, `scan_reclaim`, `census_free`). The FSInfo value is still read at mount. These
behaviours are also unchanged:

- ENOSPC: the preflight still walks at most `v->clusters` entries with the shared `scanned`
  budget, before any data is written;
- the FAT12 split-entry exclusions (`split12` in `write_free`, `directory && split12` in
  `allocate`);
- the publication order (data, barrier, detached chain, barrier, EOF link, barrier, directory,
  FSInfo);
- the transaction claim and capacity accounting.

## Host model

`tests/host/fs/fatscan.py` and `fatscan_paths.c` (host group `fatscan` in
`scripts/test/host_fs_tests.sh`). The fixture is a 512 MiB FAT32 volume with 4 KiB clusters
(130,811 clusters) and 100,000 used clusters:

- `FILL.BIN`: 88,556 clusters;
- `REG.DAT`: 4 clusters, the file in the low hole;
- `PAK0.PK3`: 11,439 clusters;
- free space after cluster 100,002, with the FSInfo hint there.

The model runs on a fresh fixture in each of two modes, with 24 installer writes per mode:

- **rewind:** the production Win32 path (`w32_file_call` through VFS, the FAT transaction and the
  block cache). Before each installer file, `REG.DAT` is rewritten (CREATE_ALWAYS, 16 KiB).
  Then a new file gets one `WriteFile` of 14,092 bytes and two `FlushFileBuffers`.
- **busy:** FAT transactions. The low writer truncates `REG.DAT` and appends 16 KiB. While its
  turn is suspended for device I/O with its clusters claimed, the installer's 14,092-byte
  append runs.

Both modes check every byte read back, `fsck.fat -n`, and that the volume's hint ends just past
the last allocated cluster. `--baseline` reports without the bounds.

| Per installer write (mean / max) | Before (`1e349e267`) | After |
| --- | ---: | ---: |
| rewind: FAT entry decodes | 11,490 / 11,536 | 4 / 4 |
| rewind: FAT sector fetches | 11,490 / 11,536 | 4 / 4 |
| rewind: shared-cache lookups (whole write) | 34,552 / 34,702 | 94 / 106 |
| rewind: SCAN phase, host µs | 6,005 / 6,459 | 2 / 5 |
| busy: FAT entry decodes | 11,487 / 11,527 | 8 / 9 |
| busy: FAT sector fetches | 11,487 / 11,527 | 8 / 9 |
| busy: volume hint after 24 rounds | 88,563 (behind 11,617 allocated clusters) | 100,181 (= last allocated + 1) |

The model reproduces the trial's figure of about 11,500 entries walked per 14 KB write.
The trial's SCAN phase costs about 21 µs per walked entry (243 ms over about 11,500).
At that rate, the 4–9 decodes and fetches after the fix are under 0.2 ms per write.
That is a projection, not a T23 measurement.

The bounds: at most 32 decodes and 16 FAT sector fetches per installer write.
Both bounds fail on the code before the fix.

## Existing tests that relied on the old release semantics

Five checks built an adversarial reuse: a released cluster that another file takes at once.
That happened only because a release lowered the hint:

- `tests/host/fs/test_pagefile.c` (f0-49b, trim then regrowth over a reused cluster);
- `tests/host/fs/test_cluster_cursor.c` (f3-51c, truncate then reallocate from the same first
  cluster; delete then recreate with the same first cluster);
- `tests/host/fs/chaincache_paths.c` (fx-chainwalk round 3, reuse after a defragmentation move;
  COW truncate reuse while two stale cursors exist).

With FSInfo semantics, the same reuse happens when the search wraps. Each test now sets the
volume's hint to the released cluster before the reusing write, which models that wrap. Their
invariants are unchanged: stale cursors, runs and pagefile maps must never be followed into the
reused clusters.

## Tests

All runs used `nice -n 19`, in the worktree:

- `scripts/test/host_fs_tests.sh`, with the new `fatscan` group;
- `tests/host/dos/run_file_api.sh`;
- `tests/host/dos/run_persistent_saves.sh`;
- H57 (`run_unified_file.sh --deice`);
- `tests/host/win32` `test_*file*.py` and `test_kernel32.py` (Win32 drive service and
  WriteFile over the real VFS);
- `fat.c` compiled with the kernel's i686 flags (`-Wframe-larger-than=4096`).

The counts are in `build/codex/fx-fatscan-report.md`.
