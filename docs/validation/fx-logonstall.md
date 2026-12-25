# fx-logonstall: a drive C turn holder waiting for another task's barrier

Recorded 2026-12-19 15:26 CET. Directive: `docs/directives/fx-logonstall.md`.
Base: f213f86e0 (fx-fatchain merged).

## Trial evidence (T23 boot 194, kernel upd14i)

`netshare#73` held drive C's writer turn in `file_pause` ← `fs_request_pause`
← `cache_reserve_ordered` (cache.c:1744 on upd14i). `cache.c` is unchanged
between upd14i and f213f86e0, so 1744 there is today's 1743-1748: the branch
taken when the reservation's own device has a barrier active
(`s->barrier_active`). The storage writer slept in `cache_reservation_wait`
(cache.c:1899 then, the wait while `barrier_active` or a pinned block is
busy), yet ran 3,161,310 times.

## Root cause

1. The working hypothesis (spare-slot shortage, then the drain making no
   progress, then ENOMEM) does not match the trial stack. ENOMEM returns from
   `cache_reserve_ordered`; it does not loop. The trial site is the
   `barrier_active` branch, reached before any spare-slot scan.
2. In that branch each pass reserved the set, saw the barrier, released the
   reservation and paused 1 ms. `release_locked` ends with
   `fs_event_wake(&c->changed)`, so every pass woke every `c->changed` waiter,
   including the storage writer parked in `cache_reservation_wait`.
3. Neither wait named the barrier's owner. `barrier_run` did not record it, so
   no priority was lent to it, and hungtask and `writer_stall` could not say
   who held the barrier. The trial log cannot identify that task: it is not
   netshare, the storage writer (parked at 1899, outside `barrier_run`) or
   pagerman (queued for the turn), and `batch=0 cache_held=0` rules out a
   write batch in transport.
4. Since fx-fatchain, a pager RESERVE step publishes its chunks of shared FAT
   sectors under `nosuspend`, keeping C's turn (fat.c:596). The host test
   measured such a chunk waiting 370 ms under the turn for a held barrier
   (instrumented copy: `nosuspend=1 merging=1 count=4 op=FAT_TX_RESERVE`).

A barrier never waits for a drive turn, a namespace lock or a reservation's
pins. Its waits are for write batches, busy or waited-on blocks and device
transport. So waiting for one under the turn cannot close a cycle through the
turn queue. The defects are the wake storm and the unnamed owner.

## Decision

Option taken: the turn holder keeps the turn (no change to fx-fatchain's
`nosuspend` rule) and waits correctly in the cache:

- `barrier_run` records its owner (`fs_task_token`) while `barrier_active`.
  It clears the owner when the barrier ends and withdraws lent priority with
  `fs_depend_release`. `cache_invalidate` clears the owner too.
- Every wait for another task's barrier goes through `barrier_join`, which
  names the owner (`FS_DEPEND_CACHE`). The waits are `cache_reserve_ordered`,
  `cache_reservation_wait`, `write_cached`, `barrier_run`'s entry and
  `cache_group_begin`. The kernel lends the waiter's priority to the owner
  (sync.c `ksync_depend`), as f1-98 already does for locks and turns.
  hungtask and `writer_stall wait=cache:<owner>` then name it.
- `cache_reserve_ordered` waits for the whole barrier once, holding no pins,
  instead of a reserve, release and wake cycle every millisecond.

Not adopted:

- **Release the turn before pausing.** Forbidden inside a nosuspend window
  (lost update, fx-fatchain).
- **Eager chunk publication at the end of `writesec`.** It would let chunk
  publications give the turn up. But turn-held waits for a barrier would
  remain: FAT12 split entries, non-merging publications, the fallback after
  four lost resumes, durable publications inside a window. It also needs a
  full audit of `writesec` callers for state held across the call. That is a
  latency improvement for a separate lane, not this fix.
- **`readsec` recording shared bytes.** Same reasoning.

## Sources

- Windows 98 Resource Kit (owner's read-only extraction, `build/rskt`):
  - chapter 10, `wrkc10_7.htm`: VFAT lazy-write through VCACHE;
  - `wrkc10_9.htm`: write-behind settings;
  - chapter 28, `wrkc28_4.htm`: Process Scheduler. It documents no priority
    inheritance for disk-cache waits, so lending to the barrier owner is
    CiukiOS policy (f1-98, `fs_port.h` `fs_depend`), not a Windows 98
    constant.
- `docs/design/fat-metadata-write-behind.md`, "Lazy writer scheduling and
  pressure": producers wait without retaining locks the worker needs, and
  completion latency includes "named blockers".

## Verification (host only)

| Command | Exit |
| --- | --- |
| `test_logonstall turnwait` on f213f86e0's `cache.c`/`cache.h` (scratch copy) | 1: `seq_delta <= 4` (284 writer wakeups in 300 ms, 0 owner edges) |
| `nice -n 19 timeout 900 bash scripts/test/host_fs_tests.sh --fatchain` (8 fx-fatchain modes + logonstall) | 0 |
| `nice -n 19 timeout 900 bash scripts/test/host_fs_tests.sh --cache-reservation` | 0 |
| `nice -n 19 timeout 900 bash scripts/test/host_fs_tests.sh --vcache-core` | 0 |
| `nice -n 19 timeout 900 bash scripts/test/host_fs_tests.sh --storage` | 0 |
| `nice -n 19 timeout 900 bash scripts/test/host_fs_tests.sh --bootlog` and `--writer-wake` | 0, 0 |
| test_reader_inheritance, cache_barrier_request_test, cache_writer_kick_test (their group's flags) | 0 each |
| `nice -n 19 timeout 900 python3 -B -m unittest tests/host/test_t23_boot_hang.py` | 0 |

Fixed run: writer woken 0 times in the 300 ms window. The pager names the
owner 285 times and the writer 6 times. The pager's later chunks ran short of
credits on the 128 KiB cache and drained the debt themselves (42 device
flushes from the pager's thread). Independent scan and `fsck.fat -n` were
clean.
