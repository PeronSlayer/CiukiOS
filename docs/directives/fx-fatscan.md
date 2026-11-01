# fx-fatscan: every FAT write rescans the FAT for free clusters (Quake III WriteFile 260 ms)

- **Written:** 2026-11-01 15:00 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-fatscan`, branch `wt/fx-fatscan` from `wt/beta-img8` (`1e349e267`).

## Evidence (T23 trial of img8, `712f000a`, installed from the Setup ISO)

These are the fx-q3io records from `quake3`/`Q3ADemo.exe`, which writes about 14 KB per `WriteFile`. They repeat over 33 calls.

```
[win32] write-cost bytes=14092 ms=262 kernel_ms=196 blocked_ms=40 samples=196 switches=257
[win32] write-cost-us other=59 setup=221 relay=223 pin=12 copy=16 admit=21 sync=26 turn=5
[win32] write-cost-us-fat tx=93 scan=243444 data=189 publish=349 barrier=16460 meta=454 post=5 guard=400
[win32] write-cost-ticks scan=195 (of 196 samples)
[win32] write-cost-cache lookups=12274 ... barriers=4 barrier_bytes=19456
[win32] write-cost-top c02db9c0<c02e65a3 (fs_request_current<cache_read_ahead), cache_read, cache_peek, fs_lock_take ...
```

Almost all of the cost is the `COST_SCAN` phase, the free-cluster preflight in `src/kernel/fs/fat.c`, about line 1787:
- `write_free` walks the FAT from `v->next_free` with one `fat_get_cluster` per entry;
- every free path (about lines 621, 1230, 2483 and 2531) lowers `next_free` to the freed cluster;
- the walk runs up to three times per write: preflight, data and chain.

On a busy volume, each write starts low and walks thousands of used entries. Clusters that `transaction_cluster` reports as `-FS_EBUSY` are skipped, but `next_free` stays below them.

## Scope

1. **Research and cite in `docs/validation/fx-fatscan.md`:**
   - Microsoft FAT32 specification (fatgen103): FSInfo `FSI_Nxt_Free`, "a hint for the FAT driver … where to start looking for free clusters", typically the last allocated cluster;
   - the Windows 98 VFAT / FreeDOS / Linux `fat` allocators (Linux keeps `prev_free` and does not rewind on free);
   - how Windows 98 keeps allocation O(1) amortised.
2. **Fix the allocator in the class, not only this call.**
   - `next_free` follows the FAT32 hint semantics:
     - it advances past allocations;
     - it does not rewind to every freed cluster;
     - it wraps once.
   - Clusters held busy by an open transaction must not pin the hint.
   - The three walks in one write share one search result. Reuse the preflight's selection, as the transaction path already does.
   - Add a free-space summary so a full FAT sector is skipped without reading 128 entries, if research and measurement show it is needed after the hint fix. One example is a per-FAT-sector "has free" bitmap, rebuilt on mount from the existing free count scan (about line 2859).
3. **Keep crash consistency, ENOSPC and the FAT12 split rules exactly**, including the excluded split entries. The fx-q3io host model (`docs/validation/fx-q3io.md` and its tests) must reproduce the trial figure before the fix and show the gain after. Model a volume with a low freed hole, busy transaction clusters and about 100k used clusters.
4. **Tests** (`nice -n 19`), all green:
   - `scripts/test/host_fs_tests.sh`;
   - the FAT and storage host tests;
   - `run_file_api.sh` and `run_persistent_saves.sh`;
   - H57 `--deice`;
   - the Win32 file tests: `python3 -B -m unittest discover -s tests/host/win32 -p "test_*file*.py"`, plus whatever covers WriteFile.

   Report the scan time per 14 KB write, before and after, from the host model.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-fatscan-report.md`.
