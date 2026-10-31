# fx-copyrace: COPY replay investigation

Research reviewed on 2026-10-30 before implementation. The directive names no
external specification directly; the write-behind contract inherited from
fx-dosperf cites Microsoft's [KB 247485](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/485.HTM)
and the owner's Windows 98 Resource Kit. The latter was read in place at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/`: `wrkc10_6.htm`,
"VCACHE and CDFS Supplemental Cache", and `wrkc28_5.htm`, "File System
Architecture" / "VFAT File System". These describe protected-mode caching
for reads and writes; KB 247485 distinguishes write-behind from the default
synchronous File-Commit API. They do not specify CiukiOS's journal format
or prove that a particular journal/cache interleaving is safe.

The retained failure completed 35 capacity drains, with zero supervisor
runs, before the byte assertion in `perf_cleanup`. Consequently, concurrent
lazy-worker execution is a hypothesis to test, not an established cause.
The first local replay checked all 62,914,560 bytes and the FAT ownership
audit; its process then failed at LeakSanitizer's sandbox thread inspection.
Leak detection remains enabled.

Decision: retain the existing write-behind, explicit commit, quota, repair
reserve and publication rules. Instrument byte mismatches with the file
offset, expected/actual byte, logical sector and indexed journal record;
exercise scheduling boundaries with repeatable host-only sleeps. A kernel
change requires a demonstrated mechanism and a deterministic regression.
The implementer's report records the exact source states, commands,
stress counts, first failures and outstanding integration requirements.

The completed loaded runs found zero byte/FAT failures in 50 local baseline
copies, 50 copies using the current read-only `fx-lfn2` tree, and 50 final
local copies, with seeds 1–50 and two CPU burners on the same two CPUs at
nice 19. Every copy retained 35 hard-cap drains, 126,259,200 committed journal
bytes, 126,879,744 physical written bytes, 252 barriers and zero supervisor
runs. Every native process returned 1 after complete replay verification,
with LeakSanitizer's fatal thread-inspection diagnostic; these are not
passing leak checks.

The deterministic audit completes with the VM read cache at all 11 stopped
physical write/barrier points. Its additional full-capacity schedule verifies
3,520 frozen sectors plus one newer repair sector, ordinary EAGAIN, cache
invalidation/refill, retirement, retry and replay. Existing assertions remain.
Both schedules pass the unchanged kernel, so neither is a cause-specific
regression for the original defect. A host-fixture declaration was moved
outside the optional guest-CPU block to let the complete dosvm section compile.

The full filesystem suite exits 0 with its existing ASan/UBSan-on,
LSan-off policy. Other required commands were executed, with exact nonzero
exits in `build/codex/fx-copyrace-report.md`: the native snapshot, file-API,
identity and dosvm checks emit completion records, while leak-enabled exits
remain nonzero. Full H57 qualification stops before H61, and the desktop-C
class stops in setup; neither suite is green. The original corruption still
has no reproduced offset/value or established cause. No production fix or
acceptance closure is claimed; the Beta block remains.

## Round 2 (2026-10-31): the lead's FAT-window hypothesis is refuted, and the recurrences are memory faults outside the program

Tree: `wt/fx-copyrace2` at `b5ea9c8d1`, the Beta line with fx-irqstack.

### The FAT-window hypothesis

**Every provider writer advances `fat_seq`.** The writers of the logical
provider are:
- fat.c `writesec`, for FAT, mirror, directory and data sectors, which calls
  `blkdev_fat_changed` after every logical write;
- `provider_write` (dosvm_disk.c `disk_write_credit_locked`, which also
  advances the counter);
- guest INT 13h, through `dos_file_volume_raw` and then `blkdev_write` on the
  same view, or through `dosvm_disk_write` outside the partition.

The other paths leave the logical content unchanged, so they need no
advance:
- freeze, writeback and retire move records between the buffer, the frozen
  batch and the committed journal;
- replay runs at provider open, before the window is attached, and attaching
  advances the counter.

**The window's read check is a sequence lock.** A reader loads `fat_seq`,
reads the provider, then stores the slot. Every writer completes its write
before it advances the counter. A slot can therefore only match a sequence
under which its bytes were current.

**No stale hit in a full H57 run.** A scratch build checked every window hit
against a fresh provider read:
- the whole H57 `--deice` suite: 40 boots, 1,188,271 hits, 0 stale;
- space-copy alone: 155,394 hits, 0 stale.

**The lead's failure had a broken journal.** Its replay validated only
57,568,256 of the 126,010,368 committed journal bytes
(`committed=57568256`). The journal's own SHA-256 records stopped
validating there. No inner FAT state can break the hash chain.

### The recurrences are changed bytes in a deterministic run's journal

**The run is deterministic.** In `--dosperf-space` the supervisor thread
never runs: `supervisor_runs=0`, and notifications are suppressed. Time is
`g_ticks`, and the image is identical between builds.
- Three logs of the same run are byte-identical once the `cpu_us`
  measurements are removed.
- The harness's own space-copy log and a direct run's log are identical, and
  so are the two binaries.
- Over 200 runs, the replay input was identical every time: the SHA-256 of
  the whole 512 MiB outer disk after the cache discard. All 200 replays
  verified.

**Neither recurrence reproduces on re-execution.**
- Direct runs: 408, with 6 to 8 in parallel, some next to a RAM pattern
  check.
- Hashed runs: the 200 above.
- Harness runs: 71, counting `--space-only` and `--deice` across the
  irqstack, Beta and copyrace2 trees.
- Sentinel runs under load: 96.

None of these 775 runs failed. Both failures fell between 05:50 and 06:10.

**One flipped bit reproduces both recurrences exactly.** A scratch build of
the HEAD harness flips one bit of the committed journal on the outer disk
after the run and before the replay.
- **Flip at journal offset 57,568,868**, inside the batch after the
  57,568,256 marker. The output is the lead's evidence byte for byte:
  `H57 COPY mismatch offset=28708864 expected=5a actual=00 lba=56792
  record=0 batch=0 journal_byte=ffffffff committed=57568256`, with zeros
  from 28,708,864 to the end.
- **Flip at offset 1,546**, in the first batch. The whole log is
  byte-identical to the irqstack agent's failing log (`GROW.DAT` missing,
  `vfs_stat ... = -2`), once `cpu_us` is removed.

Before the replay starts, the failing log matches a passing run line for
line: every write, commit, counter and the final `committed=126010368`. The
committed journal therefore changed after the run had produced it
correctly. A deterministic single-threaded computation cannot do that.

**Host conditions.** The two recurrences, 05:53 and 06:08, fell in a window
of heavy host load:
- six QEMU calibrations were running;
- the host swaps to zram with swappiness 150;
- in the same window, a link of an unrelated, unchanged `dosvm_test` failed
  with a corrupt relocation that never reproduced (six relinks);
- at 06:38 a QEMU TCG process segfaulted;
- the 2026-10-28 memory note recorded a 148 MB file that hashed differently
  between reads under load.

The original 2026-10-30 14:30 failure was also on a heavily loaded host.

**Not found by user-space checks.** A RAM pattern check never found an
error, alone or under load: 8 GiB × 30 passes, plus 6 to 9 GiB beside the
replays. It cannot see every region or every condition.

### Decision

Kernel and storage code are not changed.

The H57 harness gains a sentinel (`unified_perf_test.inc`). Every replayed
run:
- keeps the journal bytes it committed, as read through the provider before
  the abandon;
- compares them with the outer disk before the replay, and asserts that they
  are unchanged;
- prints `H57 JOURNAL ... sha256=` and asserts that the replay validates at
  least every committed byte (`H57 REPLAY`).

At the next recurrence, the sentinel names the class. A changed byte at a
named offset, with a single changed bit, is a host memory fault. An
unchanged journal that replays short is a journal defect. A complete replay
with wrong data is an inner FAT/IFS defect.

Injected single-bit flips abort the run with `H57 JOURNAL changed
first_offset=...` before the replay.

Remaining for the lead and owner: check the host's RAM stability
offline, for example with memtest86+, with the memory profile as configured
and under load. Until then, an H57 data-integrity failure that comes with
`changed_bits=1` is host evidence, not a CiukiOS defect.

## Round 3 (2026-10-31): the hard-cap short replay, and the lead's marker hypothesis

**Evidence.** beta-img5, H57 `hard-cap-2048` at 10:27. The journal was
unchanged since the run committed it (`changed_bytes=0`,
`sha256=8d38b2ae…`), but the replay validated 3,594,752 of 12,610,560
bytes.

**The marker hypothesis is refuted.**

The code rules it out:
- A batch's marker uses the frontier and hash that `dos_save_freeze`
  captured (`dos_save.c:138`); the marker writes them at `:162`.
- `s->committed` and `s->hash` change only in three places, none of which
  can run while that batch is in flight:
  - in `dos_save_retire` (`:178`), which completes that same batch;
  - in `save_commit`, which a buffered journal never reaches (`:238`);
  - at open.
- `dos_save_freeze` refuses while a batch is being written (`:124`). So no
  synchronous commit, second capture or lazy drain can move the frontier
  between a batch's freeze and its retire.

The data rules it out as well:
- The failing journal's SHA-256 is the journal of every passing
  `hard-cap-2048` run (8d38b2ae…). Those bytes replayed whole in all 544
  runs since: 400 and 16 before the reboot, 64 with forced swap round
  trips, and 64 after the reboot, with up to 8 in parallel.
- A marker written with a stale field would fail on every replay.
- Once `cpu_us` is removed, the failing log is identical to a passing run
  up to the replay line.

**The signature is a transient fault while the replay reads.** A scratch
build flips one bit of one byte the replay reads, once, with the disk
correct. This reproduces the beta-img5 lines exactly:
- flip at offset 3,595,300: `changed_bytes=0 … sha256=8d38b2ae…`, then
  `H57 REPLAY validated=3594752 committed=12610560`;
- flip at offset 7,191,000: `validated=7190528`.

The replay always stops at the previous commit marker. In this workload
every commit boundary is a capacity lazy-defer frontier (1,024, 3,594,752,
7,190,528 and 10,786,304), so "the frontier at the lazy-defer" only
identifies the batch that was misread.

The earlier recurrences fit the same class:
- the space-copy replay that stopped at 57,568,256;
- the replay that lost `GROW.DAT`.

Their logs match passing runs to the end of the run, and the same
journals replay whole on re-execution.

**The host has corrupted memory.** The btrfs root filesystem logged
metadata checksum failures at:
- 2026-10-30 00:09 and 2026-10-31 00:49, at logical 180731904;
- 2026-10-31 10:54, at logical 425574612992.

The last one made the filesystem read-only and forced the reboot. The
device error counter reads `corrupt 4`. Both DUP mirrors hold the same
wrong content, so the block was already wrong in memory before btrfs wrote
the two copies. This is the btrfs signature of RAM or CPU corruption.

It falls in the same uptime as:
- all four H57 recurrences (2026-10-30 14:30, 05:53, 06:08 and 10:27);
- the unreproducible linker relocation error at 05:52;
- the QEMU TCG segfault at 06:38;
- the 2026-10-28 file that hashed differently between reads.

**Changes (harness and tests only).**
- **Replay retry.** `unified_perf_test.inc`: a short replay of an
  unchanged journal writes the committed bytes back, replays from a fresh
  provider and prints `H57 REPLAY retry … class=transient|deterministic`.
  The run still fails.
- **Every reopen replays every committed byte.**
  `storage_commit_test.inc`: every abandon records the committed frontier,
  and every reopen asserts that the replay validated at least that
  frontier. This covers all the drain, defer, unwind, retry and cut
  schedules of the saves suite.
- **Commit during writeback.** `snapshot_test.inc`,
  `snapshot_commit_during_writeback_test`:
  - it fills the shared capacity and stops the full batch at its first
    physical write;
  - from the foreground it tries a synchronous commit, a second capture, a
    lazy drain and a capacity-rejected write, each expected to return
    `-FS_EAGAIN` and leave the frontier and hash unchanged;
  - it then retires the batch, retries, commits, cuts power and requires a
    whole replay.

  It passes on the current code. Under a mutation that lets a synchronous
  commit run during a writeback, the test does not pass: the run deadlocks
  on the outer volume and the probe's 10-second wait aborts it.

**Decision.** No production change, because no software interleaving
exists. Lifting or keeping the image block is the lead's call, on host
evidence. The host's memory needs an offline test (memtest86+, the memory
profile as configured) before any further acceptance evidence from it is
trusted.
