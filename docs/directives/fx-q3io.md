# fx-q3io: Quake III still stops responding: a 512-byte game read walks 11,413 FAT links, and WriteFile still costs about 540 ms per call

- **Written:** 2026-10-31 14:08 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3io`, branch `wt/fx-q3io` from `wt/integ-beta`. It contains fx-chainwalk rounds 1–3 and fx-w32write.

## Evidence

The evidence is acc-t23 case `acc-quake3`, run `efdefe98`, on Beta image `ee36794b…` (build `ad1c9de0d`). The serial log is `/home/peronslayer/Desktop/CiukiOS-wt-beta-img5/build/test-runs/acc-t23/efdefe98/serial.log`. The case fails `installer-never-not-responding` and `game-never-not-responding`.

### A. Game reads walk the FAT chain from far away

Serial line about 10352:

```
[storage] vfs_hold drive=C ms=358 task=quake3.exe#67 op=read site=win32 ... read_bytes=512 cache_hits=11415 chain_steps=11413 scope=file
[win32] syscall-slow pid=15 ... name=ReadFile ... ms=358 wait=cache
```

- **The cost.** In the windows that follow, the game's thread spends 680–700 ms of kernel CPU per second, then the console window is "not responding" for 5–7 s.
- **Why.** Quake III reads its large `.pk3` archives with random seeks. fx-chainwalk shares verified runs bounded by `FAT_SHARE_CLUSTERS` (64) plus a checkpoint table. A seek far from any cached position still walks thousands of links, each a cache lookup that is costly under TCG and not free on a Pentium III.

### B. WriteFile cost did not change on the real path

The Quake III Demo setup's extraction produced 598 `[win32] syscall-slow ... name=WriteFile ... wait=transport` records:
- a median of 539 ms each and a maximum of 1,097 ms, 337 s in total;
- the same median as before fx-w32write (541 ms in run `4dada0fc`);
- constant over the whole extraction, so it does not grow with file size.

The caller's task spends 620–650 ms of kernel CPU per second and only 50–70 ms blocked. Between writes the setup also issues two `[win32] flush ... bytes=0` calls.

fx-w32write's host model, in `tests/host/fs/w32write.py` and `build/lead-scratch/reports/fx-w32write/`, measured 127,000 cache descriptor visits per call and removed them. The real path's cost is elsewhere, or the model does not exercise the real configuration.

## Scope

1. **A, random reads in large files.**
   - Give each file identity a sparse cluster index, so a seek anywhere in a file costs at most a small bounded number of FAT links (for example, a checkpoint every 64 clusters, built lazily during walks).
   - Invalidate or extend it exactly when the chain changes: append, truncate, defragmentation move, delete.
   - Keep fx-chaincache and fx-chainwalk's verification rules, and the memory bounds on the target class (state the bound per open large file).
   - Record what Windows 98 VFAT and VCACHE do (Resource Kit in `build/rskt/`). Linux's `fat_cache` and FreeDOS's cluster lookup are useful references too.
   - Host test: random 512-byte reads across a 46 MB fragmented and contiguous file. Bound the chain steps per read. It must fail before the fix and pass after.
2. **B, the real WriteFile cost.**
   - Follow the real call path end to end, not a model of it:
     - the Win32 process;
     - the transport (`wait=transport`);
     - the w32srv side, if any, and the native write;
     - the 32-page contiguous relay allocation (`W32_WRITE_RUN`);
     - copies, VFS locks, FAT allocation, the cache and the five C2 barriers.
   - Add a rate-limited evidence record, for example `[win32] write-cost`, with per-phase microseconds (relay allocation, copy in, lock wait, FAT transaction, cache insert, barriers, transport), so the next acceptance run names the phase.
   - Find and fix what costs a constant ~450 ms of kernel CPU per call. Candidates:
     - a contiguous allocation that scans or compacts;
     - a per-call cache or PFN walk the model did not reach;
     - the image's real cache size;
     - a per-call map or unmap, TLB flush or zeroing of a large relay.
   - Explain why fx-w32write's model missed it.
   - Durability stays as fx-w32write left it: FlushFileBuffers and close are durable, and the C2 barrier order is unchanged.
3. **Tests.** Run with `nice -n 19` and leak detection:
   - the new host tests;
   - `tests/host/fs/w32write.py`;
   - `bash scripts/test/host_fs_tests.sh`;
   - `run_persistent_saves.sh`;
   - `run_file_api.sh`;
   - H57 `--deice`;
   - `tests.host.win32.test_kernel32`;
   - `tests/host/win32/installers/`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds: the lead reruns `acc-quake3` and reads the new record.
- Never copy game bytes into tracked files.
- Write the report to `build/codex/fx-q3io-report.md`.
