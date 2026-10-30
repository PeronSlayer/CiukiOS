# fx-chaincache: a small read never walks the FAT chain from the first cluster

- **Written:** 2026-10-30 12:25 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-chaincache`, branch `wt/fx-chaincache` from `wt/integ11b` (`fecd0cffd`).

## Evidence

The Quake calibration run `f7057b70` on image `af6a3cec…` logged 144 `[storage] vfs_hold drive=C` records from the DOS VM's own task. `build/codex/evidence/quake-f7057b70-vfs-hold.log` holds them all. The drive hold time grows with `cache_hits`, at about 10 hits per millisecond, not with the bytes read:

```
ms=1312 read_bytes=512   cache_hits=13828
ms=1340 read_bytes=28    cache_hits=13980
ms=1272 read_bytes=16384 cache_hits=11860
ms=798  read_bytes=65536 cache_hits=9488
```

- **The cause.** A 28-byte read with about 14,000 cache hits walks the FAT chain from the file's first cluster to the read position. `ID1\PAK0.PAK` is about 18 MB and Quake reads it at random offsets, so every read pays an O(file size) walk while holding drive C.
- **The same class on Win32.** fx-q3shortcut recorded Win32 `ReadFile` calls of 270–450 ms whatever their size. Its report could not attribute them; check them against this cause.
- **The existing hint.** `struct fat_cursor` (`src/kernel/fs/fat.h:27`) is a position hint, and `fat_read_cursor` uses it. fx-quakepak2 left this question open: is the hint carried by the unified IFS (SFT) reads, the DOS file API, the Win32 handle reads, and `vfs.c:1669`'s `fat_chain_walk`?

**Windows 98:** VFAT keeps per-open-file cluster position state. FreeDOS's `f_node` keeps `f_cluster` and `f_cluster_offset` for the same reason. So a sequential read costs O(1) per cluster, and a seek costs O(distance) from the cached position, not from the start.

## Scope

1. **Measure first.** Add a host counter of FAT chain steps per read request, exposed in the existing read evidence. Reproduce: an 18 MB file with the production cluster size of the desktop C:, read the way Quake reads it (directory at the end, then lumps at random offsets) through every path that reaches FAT:
   - the unified IFS (INT 21h 3Fh through the fork);
   - the DOS file API;
   - Win32 `ReadFile`;
   - native `read`/`pread`.

   Record the steps per read before the fix.
2. **Fix the class.**
   - Every open-file object of each path carries its own cursor, as VFAT and FreeDOS do: the SFT entry or its IFS handle, the Win32 handle, the native file description.
   - The cursor is invalidated correctly on truncate, extend, COW and remount through the existing generation.
   - A backward seek restarts from the nearest known position: keep a small bounded per-file run or extent list (for example the last N runs), so a random read over a contiguous file costs O(1) runs, not O(clusters).
   - Writes keep their write cursor semantics.
   - No unbounded memory: the cache is per open file, with a fixed size.
3. **Bound it in tests.**
   - Sequential and random reads of the 18 MB file cost at most a small constant number of chain steps per read. Assert it.
   - The `vfs_hold` record carries the chain-step count, so a QEMU run can show the effect.
   - The durability, COW, truncate and multi-handle tests stay green, including two handles on the same file, a write through one and a read through the other.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19` and leak detection:
  - `scripts/test/host_fs_tests.sh`;
  - H57 (`tests/host/dos/run_unified_file.sh --deice`);
  - the file API;
  - the unified fork;
  - the saves test;
  - the DOS identity test;
  - the dosvm section;
  - the Win32 kernel32 file tests;
  - `test_kernel_latency.py`.
- Never call a failure a sanitizer limitation unless every functional assertion completed. Respect the 4 KiB target frame limit; compile the touched kernel files with the production i686 flags.
- Write the report to `build/codex/fx-chaincache-report.md`, with the before and after chain steps per path.

## Lead decision (2026-10-30 14:37): arbitrary fragmentation

The bounded eight-run cache with generation checks is accepted. Repeated random reads drop from up to 3,428 FAT steps per read to zero on all five paths, for contiguous, three-run, interleaved and reverse allocation. An arbitrarily shuffled chain stays slow (up to 4,166 steps per read) and is out of scope. Windows 98's VFAT and Linux's FAT cache both degrade on heavily fragmented files, and Windows 98's answer is Disk Defragmenter (G29 implements defrag), not a per-file index. Revisit only if a calibration or trial run shows a fragmented game file.
