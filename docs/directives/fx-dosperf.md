# fx-dosperf: a DOS program writes to C: at disk speed

- **Written:** 2026-10-30 01:30 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: critical path of the 1.0 Beta** (the DOS installer calibrations).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf`, branch `wt/fx-dosperf` from `wt/integ11b` (`dfc94cd90`). That base contains fx-dosc-commit with amendment 1, fx-wgate with amendments 1 and 2, and the lead's `do_close` fix.

## Evidence

Calibrations on QEMU (qemu-t23 profile), image `d12a0978…` (build `b04923b1b`), 6 parallel TCG guests:

- **No more read-only volumes.** No `readonly` records appear anywhere; fx-wgate works.
- **Large copies fail as short writes.** A FreeCOM `COPY D:\SYSTEM\MEDIA\DUKE2\*.* C:\MEDIA\DUKE2` (a 1,074,843-byte file) fails with "Unable to write to file … probably disc full? (1074843 bytes required)", while C: has about 79 MB free.
  - blakestone fails the same way with a 1,424,521-byte file.
  - The copy runs more than 35 s with no screen change before it fails.
  - The ATA counter goes from issued=7467 to 14262 in about 65 s (about 100 commands/s).
- **The lazy commit times out.** duke2 logs `[dosvm] lazy-commit vm=1 generation=7526 error=-205 committed_bytes=1124352 pending=1910`; -205 is `VFS_ETIMEOUT`. Another run logs five such timeouts.
- **Installers are slow too.** Smaller installer writes progress, but an extraction progress bar advances only every 10–20 s.
- **The host is not the bottleneck.** Host `fdatasync` on `build/` (btrfs, qcow2 `cache=writeback`) has a median of 7.7 ms and p90 15.6 ms during the batch.

**The fx-wgate host model measures the cost directly.** A 1 MiB copy through the production IFS needs 2,746 outer barriers and writes 23,081,472 physical bytes: a 22× write amplification, and about 2.7 barriers per KiB.

**Why the copy fails.**
- `dos_unified_ifs.c` `do_rw()` returns a partial count when a write request ends in an error after some data was written.
- `DOS_FILE_WRITE_BUDGET_US` is 30 s.
- So one FreeCOM chunk that needs more than 30 s becomes a short write, and COPY reports "disc full".

**Why every inner barrier costs a commit (lead reading).** In `src/kernel/vm/dosvm_disk.c:733`, `provider_flush` runs `dos_save_commit()`. Every device flush of the VM's private FAT mount, the durable barrier of every FAT transaction on C:, therefore becomes a full journal commit with two outer barriers and its outer FAT updates.

## The Windows 98 model

On Windows 98, VCACHE is a write-behind cache:
- a DOS program's writes complete into the cache and are written back lazily, after a few seconds;
- a COPY of a few MiB issues no disk flush per write;
- FAT updates are cached the same way;
- durability comes from the lazy writer, explicit commits (INT 21h 68h/6Ch, close of a written file when write-behind is off) and shutdown.

Research it in the Resource Kit (`build/rskt/`: the VCACHE and file system chapters) and KB 247485, and record the sources.

## Scope

1. **Measure first.** In the host models (production IFS, provider, journal, outer FAT and VFS and cache, with a model of the ATA command cost and of host `fdatasync` at 8 ms), measure a 1 MiB and a 4 MiB COPY in FreeCOM chunk sizes. Record per MiB:
   - barriers, journal commits and outer FAT transactions;
   - physical bytes, ATA commands and elapsed model time.

   Find where each barrier comes from: the private FAT transaction barriers through `provider_flush`, the journal append protocol, the outer FAT updates of the journal file, or the cache write-back.
2. **Make inner barriers cheap.** The journal already gives the desktop C: atomicity: a committed marker covers a consistent state. So a durable barrier of the private FAT mount must not become a journal commit.
   - Redefine the private mount's flush as "a consistent point": a C2 group boundary the next commit may include. Keep fx-wgate amendment 2's rule that a commit only covers complete publications.
   - Journal commits happen:
     - lazily, about 3 s after the last write, on the lazy worker;
     - on the explicit commits fx-dosc-commit defines (INT 21h 0Dh/68h/6Ch, close of a written file, FCB close);
     - at seal.
   - An INT 21h write never waits for a lazy commit or a barrier, unless the journal's buffered capacity is full. Then it waits a bounded time for the lazy worker, never 30 s.
3. **Targets**, in the host model:
   - a 1 MiB COPY needs at most about 8 outer barriers in all, including the close commit;
   - physical write amplification at most 2×;
   - model time per MiB at most 1 s at the 8 ms fdatasync cost, plus ATA transfer;
   - the lazy commit never times out during a steady 4 MiB copy;
   - crash consistency and the power-cut matrices of fx-dosc-commit and fx-wgate stay green: a committed marker always covers complete FAT publications, and an uncommitted tail is lost on a power cut, as designed.
4. **Short writes.** A DOS write returns a partial count only for a real end of space or a device error. Find whether a deadline can still produce a partial count. If it can, make it a retryable INT 24h critical error, never a short write that a program reads as "disc full".
5. **Host tests:**
   - the barrier and amplification counters as assertions;
   - a 4 MiB copy with a concurrent lazy worker;
   - the existing persistent-save, desktop C:, DOS identity and dosvm suites;
   - update the measurements in `docs/validation/fx-wgate.md` and `docs/validation/fx-dosc.md`.

   Update `docs/design/unified-dos-contract.md` and the f0-42 contract (`docs/design/win98-class-resource-management.md`, cache section).

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - `tests/host/dos/run_persistent_saves.sh`;
  - `tests/host/dos/run_file_api.sh`;
  - `discover -s tests/host -p test_dos_desktop_c.py`;
  - `tests.host.security.test_dos_identity`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`.
- LeakSanitizer cannot run in your sandbox. Report every non-zero exit with its first failing assertion. Never call a failure a sanitizer limitation unless all functional assertions completed.
- Write the report to `build/codex/fx-dosperf-report.md`.

## Amendment 1 (2026-10-30 03:17, lead): writes never wait for an idle commit

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf2`, branch `wt/fx-dosperf2` from `wt/integ11b` (`0271366f9`).

**Lead decisions on the round-1 report:**
1. The measured 2.01× write amplification is accepted with the current journal wire format; packed records are deferred.
2. The volume writer turn and the provider gate still span durable I/O, so a write that arrives during an idle (non-capacity) commit waits for it. Implement the report's design:
   - freeze a complete-publication snapshot for the commit;
   - admit new writes into a separately owned next batch while the old batch becomes durable;
   - review retry, hash, index, quota and memory ownership together, with fx-wgate amendments 2 and 3 (interrupted mirrors, queue expiry).

**Tests:**
- a write issued during a slow idle commit completes without waiting for its barriers;
- a power cut at every point of the overlap, after which replay gives either the old commit or the new one, never a mix;
- quota and memory bounds hold;
- the 1 MiB and 4 MiB copy counters stay within round 1's bounds.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the persistent saves, file API, desktop C:, DOS identity and dosvm-section tests and `scripts/test/host_fs_tests.sh`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf2-report.md`.

## Amendment 2 (2026-10-30 03:36, lead): a 10 MB copy must not fail

Same implementer and worktree as amendment 1. The worktree already holds a partial implementation of amendment 1: review it and continue it.

**QEMU evidence**, image `a41f1240…` (integration 11b with round 1): hexen run `44918bb0`, calibration step CALCOPY (`/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/hexen/03-direct-zip-1.png`).
- DM.DOC, DM.EXE and HEXEN.EXE (875,885 bytes) copy correctly; 1 MB copies (duke2) work too.
- `COPY /B D:\SYSTEM\MEDIA\HEXEN\HEXEN.WAD C:\GAME\HEXEN\HEXEN.WAD` (10,644,136 bytes) fails after about 40 s with INT 24h "Error writing to drive C: DOS area: write fault". FreeCOM then reports "Unable to write to file … probably disc full?".
- During those 40 s the VM is busy (busy_pm 520–680), while the ATA counter advances only by about 520 commands: the data is not reaching the disk.
- No `[storage]`, `readonly` or lazy-commit record appears. The journal sealed cleanly at EXIT, with 2,121,728 bytes committed.

**Likely cause (lead reading).** The write path hits the journal's buffered capacity. The INT 21h write then waits for the lazy worker, while its own request holds the private volume's writer turn or the provider gate that the commit needs. The wait ends at the request deadline (VFS_ETIMEOUT), which DOS raises as a write fault.

**Required:**
1. **No self-deadlock on capacity.**
   - A write that waits for capacity releases what the commit needs, or the commit can run without it: the batch overlap of amendment 1.
   - A single DOS write never fails with a deadline while the disk is healthy and space is free.
   - **Test:** a 12 MB single-file COPY in FreeCOM chunk sizes through the production IFS, provider, journal and outer FAT, with the 8 ms flush model. It completes with no error. Assert the longest single INT 21h wait (target ≤ 2 s per request) and the total model time.
2. **Log the IFS failure table.** `dos_unified_ifs.c` records `s->failure[]` (function, error, name) but never logs it. Add a rate-limited `[dosvm] ifs-fail fn=… err=… name=…` record so that future failures are named on the serial log.

**Rules:** as amendment 1.

**Amendment 2, addendum (2026-10-30 03:41).** duke2 run `203d69a0` on the same image fails in the same way when it writes in small chunks.
- PKSFX self-extraction writes `NUKEM2.CMP` (1,597,208 bytes) in small chunks after two other files, and gets INT 24h "write fault".
- About 255 ATA commands go out in 64 s.
- A single 1 MB `COPY` works.

So the failure depends on the accumulated dirty data or elapsed time, not on the size of one request. The 12 MB test must also run with small writes (512 B to 4 KiB, PKSFX/PKUNZIP-style), with several files in sequence.

## Amendment 3 (2026-10-30 05:00, lead): one growing open file stops at a fixed size on the real image

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf3`, branch `wt/fx-dosperf3` from `wt/integ11b` (`57da2401b`). That base contains amendments 1 and 2 (`f5ab8834f`), fx-wgate 1–3, fx-dosdrive 1, fx-gameport 1 and fx-q3resp 1.

**QEMU evidence**, image `4e093628…` (qemu-t23 profile, 512 MiB RAM). Serial logs are under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/<run>/serial.log`.

The new record names every failure: a redirector write (INT 2Fh 1109h) ends with VFS_ETIMEOUT, which DOS reports as error 29, write fault. The cases:
- **duke2 `794cd714`:** `[dosvm] ifs-fail fn=1109 err=-205 name=NUKEM2.CMP dos=29`. NUKEM2.CMP (PKSFX inflation) stops at exactly **1,597,208 bytes (0x186218)**. Image `a41f1240` stopped at the same byte, before amendments 1 and 2.
- **hexen `1f2a2ca4`:** `ifs-fail fn=1109 err=-205 name=HEXEN.WAD` (COPY /B, 10.6 MB), after about 44 s of busy VM.
- **doom:** De-ICE copies `DOOMS_19.EXE` (2,433,820 bytes) and gets "Big problems writing to disk!" at about 1.58 MB, `ifs-fail fn=1109 err=-205 name=DOOMS_19.EXE`.

Writes spread over several files pass, even when larger in total. duke2 wrote about 1.29 MB in closed files (a 1,074,843-byte COPY and others), then failed only inside NUKEM2.CMP. So **the limit is about 1.5 MiB written into one file that stays open**, deterministic to the byte.

During the wait:
- the disk is idle: ata0 depth 0, `issued` barely moves;
- each reflected interrupt costs about 35 ms (`perf_cost cause=rm_int exits=40 us=1391002`);
- no lazy-commit record appears.

About 3,120 data sectors is close to 3 MiB of journal records (header plus data per 512-byte sector), plus FAT and directory sectors.

**Likely mechanism (lead and calibration reading).** While a file stays open and grows, its FAT publication (the cluster chain extension, and the directory entry size that FreeDOS updates at close or commit) is never "complete". The lazy commit can then never freeze a snapshot (fx-wgate amendment 2 / fx-dosperf amendment 1 rule). The journal's uncommitted capacity (a cap near 3 MiB of records) fills, and the INT 21h write waits for capacity until the 30 s deadline. The host 12 MiB copy model passes, so it does not reproduce the real order of operations. Possible differences:
- the redirector call sequence (FreeDOS fork 1109h writes through the DFV2 adapter);
- when the directory entry is published;
- the kernel's lazy-worker scheduling against a busy VM;
- the cache sizing of a 512 MiB machine.

**Required:**
1. **Reproduce first.** Write one 4 MiB file kept open, in 2 KiB–32 KiB redirector writes through the production FreeDOS-fork path in the H57 harness or the dosvm harness, with the production cache sizing of a 512 MiB profile and the kernel's lazy-worker scheduling. It must fail at the same kind of byte limit. Report the limit and its constant (which cap is reached and where it is defined).
2. **Fix it as a class.** A growing open file must be committable: either commit consistent points that include the open file's published clusters with its size as of the last consistent point (the Windows 98 model, where VCACHE writes back data and FAT of an open file), or let the capacity drain without needing the file closed. A commit point must never leave the FAT inconsistent.
   - **Test:** a 12 MiB single open file in PKSFX-style small writes and in COPY-style 32 KiB writes, plus a power cut mid-file. Replay gives a consistent FAT with the file at a committed size, never cross-linked or lost clusters.
3. **Logging.** Log the reason when a lazy commit is deferred (unfinished publication, capacity), rate-limited, so the next QEMU run shows it.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - the persistent saves, file API, desktop C:, DOS identity and dosvm-section tests;
  - H57 (`run_unified_file.sh`);
  - `scripts/test/host_fs_tests.sh`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf3-report.md`.

**Amendment 3, addendum (2026-10-30 05:23).** The same class appears in two more runs on `4e093628`:
- **descent2:** `ifs-fail fn=1109 err=-205 name=D2DEMO.HOG dos=29` (2,292,566 bytes; the unarchiver calls it "Error reading descent2.adv").
- **duke3d:** a variant, `ifs-fail fn=1109 err=-11 name=DN3DSW13.SHR dos=21` ("drive not ready") on a 5.8 MB copy. EAGAIN reaches DOS, probably from the 2 s capacity admission bound.

A capacity wait must never surface as EAGAIN or "drive not ready" to a DOS program either.

## Amendment 4 (2026-10-30 06:38, lead): cover the real notification path

Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf5`, branch `wt/fx-dosperf5` from `wt/integ11b` (`f7ed8a8c2`).

**Image `598f8e16…` (amendment 3) still failed on the real system.**
- duke2 logged `[dosvm] lazy-defer reason=capacity committed_bytes=2659840 pending=3125`, then `ifs-fail fn=1109 err=-205`; no commit followed.
- hexen showed the same failure.

**Cause (lead).** The only supervisor notification for the lazy commit is `dosvm_disk_tick_one()` → `proc_notify()`, called from the VM's own PIT tick on the VM's own thread. That thread is the one waiting in `dosvm_disk_write_ready()`, so no notification is ever sent, no commit runs, and the write times out at the buffer watermark. H57 drives `dosvm_disk_poll_one()` externally, so it missed this.

**The lead's fix, `214404885`.** The capacity loop sets `save_lazy_notified`, calls `proc_notify()` itself, and waits up to `DOS_FILE_WRITE_BUDGET_US`.

**Required:**
1. **Review the fix** against the supervisor's actual scheduling: `supervisor_poll` → `dosvm_client_poll` → `dosvm_disk_poll`. Check:
   - that `proc_notify()` really wakes the supervisor while the VM task sleeps in `r->pause()`;
   - that `dosvm_disk_poll_one()` can run the commit while this request waits, given `save_view_busy`, the writer turn and the provider gate;
   - that no other path depends on the VM's own tick for durability: the idle deadline, close commits, and the timer in a halted VM.

   Fix what remains.
2. **A regression that models the real threading.** The VM thread blocks in the capacity wait and runs no PIT tick; the supervisor runs only when notified. A growing 6 MiB file must commit and complete.

   Also run the same regression without the kick: it must fail at the watermark, which proves the test models the defect.
3. **Validation.** Update `docs/validation/fx-dosperf.md` (or the fx-dosc/fx-wgate records the earlier amendments used).

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the persistent saves test, H57 (`--deice` and `--dosperf-only`), the file API, the DOS identity test and the dosvm section, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf5-report.md`.

## Amendment 5 (2026-10-30 07:29, lead): a single write's CPU cost grows with the file's size

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Critical path of the Beta DOS titles.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf6`, branch `wt/fx-dosperf6` from `wt/integ11b` (`10fbc59ca`). That base contains amendments 1–4, the lead's capacity kick and the `[dosvm] lazy-run` records.

**QEMU evidence**, image `67674443…`, hexen run `a479c701`, generation 7372. Serial records, in order:
- `lazy-run ms=19 result=0 pending=2->0`, then lazy runs with 0->0;
- CALCOPY creates DM.DOC, DM.EXE, HEXEN.EXE and HEXEN.WAD (10,644,136 bytes, `COPY /B`);
- `lazy-defer reason=idle-deadline committed_bytes=1851392 pending=1`;
- `ifs-fail fn=1109 err=-205 name=HEXEN.WAD dos=29` (INT 24h write fault);
- `lazy-run ms=71 result=0 pending=17->0`; the Retry fails the same way, then `lazy-run ms=48 pending=10->0`.

What this rules out and points to:
- **Not journal capacity.** Between the idle defer and the fault there is no capacity defer and no lazy run, and only 17 sectors were pending.
- **CPU-bound inside one request.** For about 44 s (22 perf windows) the VM shows exits=0 and busy_pm 520–690: its thread is busy inside one INT 2Fh 1109h write until the 30 s request deadline. Meanwhile the ATA counter rises only by about 110 commands.
- **A size-dependent cut-off.** The cut-offs in every title fall at about the same file size: 1,570,816–1,597,464 bytes across DESCENT.HOG, NUKEM2.CMP, VSWAP.BS1, HOCUS.DAT, DOOMS_19.EXE and HEXEN.WAD, on several images.

So the CPU cost of one redirector write grows with the file's size or offset, and crosses 30 s near 1.5 MiB. Candidates:
- the cluster chain walked from the start for each write: the absolute `vfs_seek` in `dos_unified_ifs.c` `do_rw`, cursor invalidation, or the write cursor;
- the free-cluster search restarting on every extension;
- FAT or directory updates per chunk that rescan;
- journal index or replay lookups for every nested FAT sector read through the provider;
- the outer journal file's own cluster chain walked on every provider read or write.

Each nested FAT sector read goes through the provider, the journal index and the outer FAT32 file, so a linear walk costs far more than in a plain FAT.

**Required:**
1. **Measure.** In the H57 harness (fork redirector, production IFS, provider, journal, outer FAT32 file and cache), write one 12 MiB file in COPY-style chunks and in PKSFX-style small chunks. Record per write against the file offset:
   - FAT sector reads and directory reads;
   - provider reads;
   - journal index lookups;
   - outer-file cluster walks;
   - CPU instructions or model time.

   Find what grows with the offset.
2. **Fix it as a class.** The cost of one write must be independent of the file's size, as with VFAT's cached cluster position, a sequential append in O(1) per chunk:
   - keep or restore the cluster cursor across the IFS seek to the current position;
   - keep a next-free hint;
   - cache the outer journal file's cluster run;
   - cache whatever else the measurement shows.
3. **Assert it.** Add a test that asserts the per-write cost at 10 MiB is within a small factor of the cost at 64 KiB, and that a 12 MiB copy completes with no request over 2 s of model time.
4. Update `docs/validation/fx-dosperf.md`.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the persistent saves test, H57 (`--deice`, `--dosperf-only`), the file API, the DOS identity test, the dosvm section and `scripts/test/host_fs_tests.sh`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf6-report.md`.

**Amendment 5, addendum (2026-10-30 07:39): the second failure class on the same image.** The worktree may hold partial work from a first start of this amendment: review it and continue it.

- **duke3d `c510369b`** (generation 7365, COPY of DN3DSW13.SHR, 5.8 MB, to C:\MEDIA):
  - `lazy-defer reason=capacity committed_bytes=27136 pending=3520` (the hard cap) repeats about once per second;
  - meanwhile the VM waits, it does not compute (exits=0, busy_pm 391 → 17 → 15);
  - **no lazy run happens during the whole wait**;
  - then `ifs-fail fn=1109 err=-205 name=DN3DSW13.SHR dos=29`, and on the very next line `lazy-run ms=6373 result=0 pending=3095->0 committed_bytes=3632128`.

  The supervisor's lazy commit can start only after the waiting request has left. Something the waiting writer holds still blocks it, despite the capacity kick: the provider gate, the private volume writer turn or reservations, a FAT transaction, the request scope, or the provider-level EAGAIN path at the 3,520-sector hard cap rather than at `dosvm_disk_write_ready`.
- **duke2** (generation 7418) got through the same point. Its lazy runs took 5.6 s, 12.5 s and 3.6 s while the writer waited, so the outcome is a race between the waiter and slow commits.
- **shadowwarrior `d2747668`:** the fault (`SWSW12.SHR`) comes with no capacity defer and only 0.37 MB committed.

**Required, in addition to the measurement above:**
1. Find what the waiting writer holds at the hard-cap path. Make the commit independent of it: release before waiting, or let the waiter run the commit itself on its own thread, as Windows 98's write throttling makes the writer flush.
2. Bound a lazy commit's own duration. 6–12 s for about 3,000 sectors is too slow; measure where that time goes.
3. **Test:** a writer that reaches the hard cap in mid-transaction completes, and the commit runs while it waits.

## Amendment 6 (2026-10-30 09:33, lead): a write that is making progress never times out

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Critical path.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf7`, branch `wt/fx-dosperf7` from `wt/integ11b` (`98c90ca7b`). That base contains amendments 1–5, the capacity kick and the port 60h fix.

**QEMU evidence**, image `90e64163…` (amendment 5), hexen run `91ffe926`. The serial log is `../CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/91ffe926/serial.log`, around line 815. The run gets much further than before, then stops at a deadline:
- 9 MB are committed before the fault (it was 1.5 MiB). The storage records, in order:
  - `lazy-defer reason=capacity committed_bytes=1851392 pending=3520` ×6;
  - `lazy-run ms=5977 result=0 pending=3323->0 committed_bytes=5456384`;
  - `lazy-defer reason=capacity … pending=3520` ×6;
  - `lazy-run ms=5968 result=0 pending=3364->0 committed_bytes=9061376`;
  - `ifs-fail fn=1109 err=-205 name=HEXEN.WAD dos=29`.
- For 14 consecutive perf windows (about 28 s) the VM sits inside one INT 2Fh 1109h write: two capacity cycles of about 6 s of commit each, plus the waits around them. The call then hits the 30 s `DOS_FILE_WRITE_BUDGET_US` right after the second commit.
- A commit of about 3,300 sectors takes 6 s under QEMU TCG with six guests.

**Windows 98.** A DOS write waits as long as the disk makes progress; there is no request timeout while write-behind drains.

**Required:**
1. **A progress deadline.** The write budget is a no-progress deadline. Restart it whenever a lazy or writer-assisted commit completes, or whenever capacity is freed. Fail only when no progress has happened for 30 s, so a long copy on a slow disk never surfaces as a write fault. Keep cancellation, device errors and a hard upper bound (for example 10 minutes) so a stuck device still fails.
2. **Commit throughput.** Measure where the 6 s per 3,300-sector commit goes in the host model, at the qemu-t23 cost settings: barriers, outer FAT updates, journal header writes, per-sector work. Reduce it, for example by larger coalesced outer writes and fewer barriers per commit, within the crash-consistency rules.
3. **Tests:**
   - a 12 MiB COPY with a slow-device model where each commit takes 6 s: it completes;
   - a device that stops making progress: it fails after 30 s;
   - the existing power-cut and replay matrices.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the persistent saves test, H57 (`--deice`, `--dosperf-only`), the file API, the DOS identity test, the dosvm section and `scripts/test/host_fs_tests.sh`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf7-report.md`.

**Amendment 6, addendum (2026-10-30 09:34).** duke3d run `5bca5584` on the same image hits the same deadline after 7.2 MB, while copying DN3DSW13.SHR to C:\MEDIA. Two of its records look inconsistent; explain them and fix them if they are defects:
- `lazy-run ms=11598 pending=0->0 committed_bytes=7237120`: an 11.6 s commit that reports nothing pending, yet commits 3.6 MB. It is probably a frozen batch that the pending counter no longer shows.
- An earlier lazy run of 2 s left `pending` stuck at 11.

**Amendment 6, addendum 2 (2026-10-30 09:38).** More round-7 runs on `90e64163` show the same deadline during the D: to C:\MEDIA copies:
- raptor `4169540a`, after 11.1 MB and 3 capacity cycles of about 6.1–6.3 s;
- rott `1b7d15d3`, after 11.1 MB and 3 cycles;
- shadowwarrior `7dd85646`, after 3.9 MB and 1 cycle.

Every run also starts with a `lazy-run ms=1001-2001 pending=11->11`: a commit that commits nothing, yet occupies the lazy worker for 1–2 s. Explain it and remove it. It is probably the mirror/publication wait of an open file at the idle deadline.

## Amendment 7 (2026-10-30 11:15, lead): from the Codex review of amendment 6

Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf8`, branch `wt/fx-dosperf8` from `wt/integ11b`. That base contains amendment 6 (`3d723ba66`).
- **Review:** `build/lead-scratch/fx-dosperf7-review-1050.md`. It found the progress definition, deadlines, hashing and crash consistency correct.

1. **P1: diagnostic sampling bypasses the request bounds.**
   - **Where:** `dosvm_disk.c:610` and `:620` call `disk_gate_take()`, whose retry loop ignores deadlines and cancellation. Writer assistance runs it synchronously, so gate contention can keep a DOS request, and `save_lazy_busy`, blocked beyond both limits.
   - **Required:** make the optional diagnostic snapshots non-blocking, or deadline-aware, and skip the sample on failure. Keep mandatory retirement.
   - **Test:** a contention regression in which timeout or cancellation returns although the gate is occupied.
2. **P2: cancellation reported as timeout.**
   - **Where:** `dosvm_disk.c:563` checks the local timers before `fs_request_check()`. When cancellation and expiry coincide, it returns ETIMEOUT instead of ECANCELLED.
   - **Required:** check cancellation and the request status first.
   - **Test:** cancellation at the 30 s boundary and at the hard-limit boundary, through the production capacity helper.
3. **P2: clean idle runs still queue for the writer turn.**
   - **Where:** `dosvm_disk.c:614` flushes on every due run, and the provider only finds out that nothing is dirty after writer-turn admission.
   - **Required:** skip provably clean work, or defer idle work while admission is busy. Keep publication and mirror repair, and capacity assistance.
   - **Test:** a clean-idle contention regression.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the persistent saves test, H57 (`--deice`, `--dosperf-only`), the file API, the DOS identity test and the dosvm section, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf8-report.md`.

## Amendment 8 (2026-10-30 11:43, lead): ENOSPC with space free

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Critical path: the last six large-file titles.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf9`, branch `wt/fx-dosperf9` from `wt/integ11b`. That base contains amendment 6; amendment 7 (`wt/fx-dosperf8`) is being verified separately.

**QEMU evidence**, image `af6a3cec…` (amendment 6). The serial logs are in `../CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/<run>/`. The no-progress deadline works: no more timeouts, and the journal fills and drains in about 5 s cycles. But the large copies now fail with ENOSPC:
- **hexen `5f247401`:** six capacity cycles, each with `drained=3520` and `advanced_bytes=3604992`. Then `lazy-run ms=14121 io_ms=5016 pending=0->0 drained=3520 committed_bytes=27086336`, then `ifs-fail fn=1109 err=-28 name=HEXEN.WAD dos=39`.
- **shadowwarrior `74dda2d3`:** five cycles, `committed_bytes` 21,981,184, then `ifs-fail fn=1109 err=-28 name=SWSW12.SHR dos=39`.
- **Not full:**
  - the desktop C: journal quota is 268,435,456 and about 10 % used;
  - the inner C: has about 70 MB free;
  - the outer FAT32 volume of the image (each run has its own overlay) has 34,683 free 4 KiB clusters, which is 135.5 MiB, by FSInfo and by a FAT count on the host;
  - on image `90e64163`, before amendment 6, quake committed 57 MB of journal with no ENOSPC.
- **Where it comes from:** `dos_save.c:52` `save_failed()` sets `s->full` when the store write returns `-FS_ENOSPC`, and `dosvm_disk_write_ready()` then returns ENOSPC while `v->save.full` is set. So an outer write of the `.COW` journal file returned ENOSPC with about 108 MiB nominally free.

**Required:**
1. **Reproduce.** Model the outer FAT32 with the image's real free space and fragmentation; an 8 KiB-per-cluster equivalent is acceptable if justified. Grow the journal past 30 MB in capacity cycles. Find the ENOSPC source. Candidates:
   - journal growth requiring contiguous or preallocated extents;
   - a reservation charged by amendment 6 (double-buffered frozen and active batches, marker and seal reserves) that is never released;
   - outer cache dirty-space admission returning ENOSPC;
   - the outer volume's free-cluster census during concurrent writes.
2. **Fix the class.** ENOSPC from the journal must mean real exhaustion of the volume or the quota. `s->full` must not latch on a transient reservation. A later commit or a freed reservation must clear it.
3. **Tests:** a 60 MB copy through capacity cycles with the real free-space model; exhaustion of the real volume still gives ENOSPC; replay is unchanged.
4. **Probably benign, check it:** the new `dos-fail` records show FreeDOS COMMAND probing LFN with 7160h and 7147h and getting AX unchanged (7100h), for example `dos-fail fn=7160 name=C:\FDAUTO.BAT`. Confirm this is the documented "not supported" answer, and record that these records are expected, or suppress them.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the persistent saves test, H57 (`--deice`, `--dosperf-only`), the file API, the DOS identity test, the dosvm section and `scripts/test/host_fs_tests.sh`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosperf9-report.md`.

**Amendment 8, addendum (2026-10-30 11:45): the journal grows far beyond the bytes copied.** The worktree may hold early edits from a first start; review them.

| Title (run, image af6a3cec) | File copied | File size | Expected journal (≈2× + metadata) | Journal at the ENOSPC | Ratio |
|---|---|---|---|---|---|
| terminal `f5b671e8` | TV12S.SHR | 3,748,866 B | ≈7.6 MB | 76,064,256 B (21 cycles of 3.6 MB) | ≈10× |
| duke3d `89de570f` | DN3DSW13.SHR | 5,848,108 B | ≈12 MB | 43,287,040 B | ≈3.6× |
| hexen `5f247401` | HEXEN.WAD | 10,644,136 B | ≈23 MB | 27,086,336 B | — |
| shadowwarrior `74dda2d3` | SWSW12.SHR | 13,233,269 B | ≈26 MB | 21,981,184 B | fault before the end |

- terminal's COPY step ran 298 s. On image `90e64163` (before amendment 6), terminal faulted at 7,569,408 B, a ratio of 2.0: almost done when the old 30 s deadline cut it.
- Every cycle looks the same: `lazy-defer reason=capacity pending=3520`, then `lazy-run ms=4600-5100 io_ms=4500-5000 drained=3520 advanced_bytes=3604992`. Every few cycles there is one `ms=8600-8900 pending=0->0`.

**Reading.** With the no-progress deadline, the writer keeps making "progress" while writing far more than the file, so the ENOSPC is a consequence. `dos_unified_ifs.c` (around line 320) says admission and deadline failures are retryable and that "Retry replays the same byte range". A replay that appends new records for the same sectors, advances the file position, or allocates inner clusters again would amplify exactly like this. The inner C: (about 70 MB free at the start) or a per-sector table would then be what fills.

**Required, before anything else:** reproduce the amplification with a COPY whose writes hit capacity admission several times. Make a retry idempotent:
- the same sectors are overwritten in the active batch, never appended twice;
- the position is never advanced by a failed slice;
- no cluster is allocated twice.

Assert that journal bytes per file byte stay at about 2× through 20 capacity cycles. Then re-check the ENOSPC with the amplification gone.

**Amendment 8, addendum 2 (2026-10-30 11:46).** rott `dbc7e8d5` on `af6a3cec` fails the same way: `ifs-fail fn=1109 err=-28 name=ROTTSW13.SHR dos=39`.
- The file is 3,595,834 B; the COPY step took 311 s, with 98 lazy runs.
- Its journal stopped at 76,036,096 committed bytes, almost exactly where terminal stopped (76,064,256), about 10× the file in both cases.

Two unrelated copies of 3.6–3.7 MB stopping at the same ~72.5 MiB point to a fixed ceiling, on the journal or on the inner volume as the replays allocate, not to a random failure. Find that ceiling as part of the reproduction.

**Amendment 8, addendum 3 (2026-10-30 11:47).** raptor `a5df1811` on `af6a3cec`:
- **The fault:** `ifs-fail fn=1109 err=-28 name=RAPSW12.SHR dos=39` at `committed_bytes=119,296,000`, for a 1,940,248 B file (about 60× the file). The step took 392 s, with 41 lazy runs.
- **The close lost data:** the orderly EXIT close then ended with `[dosvm] lifecycle stage=cleanup … result=-30 data_loss=1 retained=0`, after a normal `stage=stop reason=0`. So after the ENOSPC the journal went read-only (EROFS), and **the close lost the session's data**.

Journal size at the ENOSPC against the size of the file being written:

| File size | Journal at the ENOSPC |
|---|---|
| 13.2 MB (sw) | 22.0 MB |
| 10.6 MB (hexen) | 27.1 MB |
| 5.8 MB (duke3d) | 43.3 MB |
| 3.6 MB (rott) | 76.0 MB |
| 3.7 MB (terminal) | 76.1 MB |
| 1.9 MB (raptor) | 119.3 MB |

The smaller the file, the larger the journal at the fault. That fits a replay loop that rewrites the file repeatedly until a space limit tied to allocation is reached, for example leaked or re-allocated inner clusters on a C: with about 70 MB free.

**Also required:**
- an ENOSPC, real or not, must never make the journal read-only or turn an orderly close into data loss. The committed state up to the last marker stays sealed and intact; the failed write is reported to DOS, and the session continues writable for files that fit;
- **test:** a real exhaustion followed by an orderly close keeps every committed byte and reports no data loss.

## Amendment 9 (2026-10-30 12:51, lead): the three review findings on amendment 8

Amendment 8 (`780245430`) is merged into integration 11b (`4f776c20c`). The merge kept amendment 7's cancellation-first check at the top of the capacity wait and dropped the immediate `-FS_ENOSPC` on `save.full`: a full buffer waits for the drain, and only the drain reports real exhaustion.

The lead verified amendment 8 green with leak detection: H57 10, file API 77, saves 35, identity 50, dosvm 450, filesystem suite. The Codex review (`build/codex/fx-dosperf9-review-1238.md`) still found three defects.

- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf10`, branch `wt/fx-dosperf10` from `wt/integ11b` (`4f776c20c`).
- **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh`.

1. **P1: an orderly close after real outer ENOSPC discards acknowledged writes** (`dosvm_disk.c` close path, about line 967; it releases the batch unconditionally).
   - Reserve outer capacity for acknowledged buffered records and their commit and seal before acknowledging them, so that every acknowledged write can always be committed. This is the Windows 98 rule: a write that returned success is on disk after an orderly close.
   - A write that cannot get that reservation fails up front with ENOSPC (DOS error 27h through the critical-error path where DOS uses it), never later.
   - On a retryable close failure, keep ownership of the batch.
   - **Test:** real outer exhaustion followed directly by the production orderly close, without freeing space. Expect `data_loss=0`, seal and replay, and every acknowledged byte intact.
2. **P1: shrinking a large file still uses the whole-file `replace()` path** (`vfs.c:2469` → `fat_truncate()`). It allocates a second chain, can exceed the journal capacity, and on retry leaves the abandoned chain allocated.
   - Implement a resumable shrink for the private DOS store: ordered size publication, then reclamation of the tail clusters, keeping progress across interruptions and drains, as FreeDOS and VFAT do (truncate frees the tail, never copies).
   - **Test:** a nonzero shrink larger than the journal capacity, repeated drains, bounded journal growth, zero lost clusters, fsck clean.
3. **P2: a partially admitted native slice can append its data twice** (`dos_unified_ifs.c:314`).
   - Pre-admit the whole slice's sector requirement before mutating, or keep resumable publication progress across drains.
   - **Test:** inject a capacity failure after each sector of a 4 KiB slice and assert exact data-record counts with offset-distinct payloads.

**Rules.**
- No commit or staging; no QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19` and leak detection: H57 (`--deice` and `--dosperf-only`), the file API, the unified fork, the saves test, the DOS desktop C test, the DOS identity test, the dosvm section and `scripts/test/host_fs_tests.sh`.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-dosperf10-report.md`.

## Amendment 10 (2026-10-30 14:11, lead): review of amendment 9, round 11 in the same worktree

Amendment 9 (`1d0648dfc`, merged with integration 11b as `c278f848b` in `wt/fx-dosperf10`) is **not merged**. The lead's rerun is green: H57 11, file API 93, saves 41, identity 60, dosvm 631. But the review (`build/codex/fx-dosperf10-review-1403.md`) found three P1 defects, and the third is new data damage from the shrink. Continue in `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf10` on top of the current branch head, effort `xhigh`.

1. **P1: unified teardown abandons ownership on a retryable close failure** (`dos_file_vm.c:504` calls `unified_release()` before the retention check; the unmount callback clears `file_volume` and `volume_open` at `:189`; `dosvm_destroy()` then force-closes the disk at `dosvm.c:1812`, discarding acknowledged records).
   - Propagate orderly unified-close errors before clearing ownership or freeing the runtime. Keep the mount, the pending shrink, the handles and the journal for Retry. Abandon only on an explicit forced teardown or the defined device-failure path.
   - **Test:** the real production teardown chain (not stubs), with a retryable failure and then a successful retry, with every acknowledged byte intact.
2. **P1: unmount can need 512 bytes beyond its promised close capacity** (`dos_save.c:326` promises E+3072; `dosvm_disk.c:967` clears `close_sectors` before the unmount commit, and admission of the second clean-flag record demands E+3584).
   - Model and spend the unmount reservation explicitly, including its marker transitions, so close never needs fresh capacity.
   - **Test:** exhaustion with both marker parities and every endpoint alignment within an outer cluster.
3. **P1: an interrupted shrink can free a cluster that another file has since allocated** (`fat.c:1517`, phase 4 with the same `tail`: a later `writable()` completes the mirror intent and frees the cluster without advancing the shrink, another file allocates it, and resuming the shrink clears it again).
   - Keep the pending reclamation cluster out of allocation until mirror completion, accounting and shrink state are reconciled, or finish the reclamation before any other allocation.
   - **Test:** an interruption between the actual FAT mirror writes, drain and repair, an allocation by another file, then shrink resumption. Check ownership, free counts, replay and an independent fsck.

**Rules.** The same as amendment 9. Write the report to `build/codex/fx-dosperf11-report.md`.

## Amendment 11 (2026-10-30 15:41, lead): review of round 11, round 12 in the same worktree

Round 11 (`6bdb21ec4`) is reviewed (`build/codex/fx-dosperf10-review-1531.md`).
- **Fixed:** the earlier data-damage defects. The reclamation double free is closed, retryable quiesce/unmount keeps ownership, and the reservation counters are exact once mirror repair is done.
- **No new risk found:** the review found no new path that loses an acknowledged byte or double-frees a cluster.

**Lead decision.** Round 11 merges into integration 11b once the lead's verification is green, because it is strictly safer than amendment 8 alone. The three remaining findings continue here as round 12. Continue in `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf10` on the branch head, effort `xhigh`.

1. **P1: mirror repair can spend the clean-flag reservation and block close permanently.** `fat.c:2457` enters closing mode before `fat_commit()` repairs outstanding mirrors, and the repair decrements `close_sectors` at `dos_save.c:402`.
   - **Fix:** finish mirror repair and the initial commit before entering the fixed clean-flag/seal budget, and keep completed progress across retries.
   - **Test:** a close interrupted between ordinary FAT mirror writes, targeting sectors absent from the active buffer, so that coalescing cannot hide it.
2. **P2: a retryable final-seal failure does not keep unified ownership.** `dos_file_vm.c:293` destroys the binding, descriptions and mounts before `dosvm.c:1815` seals.
   - **Fix:** make sealing part of the fallible preparation phase.
   - **Test:** inject a timeout during the final seal and check that the whole ownership chain stays until Retry succeeds.
3. **P2: pending-shrink completion can fail repeatedly without draining capacity.** `dos_file_volume.c:91` → `vfs_commit()` completes shrink before committing the journal. Quiesce returns EAGAIN without draining, and a STOPPING VM gets no lazy polling (`dosvm.c:698`).
   - **Fix:** on shrink capacity pressure, repair, freeze and drain through the existing volume-flush path, then resume within the teardown budget.
   - **Test:** real buffer exhaustion with a pending shrink, without removing the injected rejection before Retry.

**Rules.** The same as amendment 10. Write the report to `build/codex/fx-dosperf12-report.md`.

## Amendment 12 (2026-10-30 17:06, lead): review of round 12, round 13 in the same worktree, not blocking the Beta

Round 12 (`1e061201a`) merges into integration 11b once the lead's verification is green. The review (`build/codex/fx-dosperf10-review-1700.md`) found no new loss of acknowledged data. It found three edge cases that remain only when the outer file system is completely exhausted.

**Lead decision.** Round 13 runs in parallel and does not block the Beta image: ordinary use and the acceptance cases never exhaust the outer volume. Continue in `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf10` on the branch head, effort `xhigh`.

1. **P1: ordinary mirror repair can block close permanently at exhaustion** (`fat.c:2541`, `dos_save.c:357`; `fat_remove()`/`release_chain()` do not pre-admit the complete mirror pair).
   - **Fix:** reserve capacity for the whole mirror intent before publishing its first copy, and keep the credit until the repair completes.
   - **Test:** exact quota and real outer exhaustion.
2. **P1: a rejected shrink leaves an obligation that blocks close permanently** (`fat.c:1578`, `dos_file_volume.c:98`).
   - **Fix:** clear newly initialized shrink state when admission rejects it before publication, and reserve the capacity needed to finish the shrink before any irreversible step.
   - **Test:** close right after real ENOSPC at each shrink phase.
3. **P2: an interrupted ordinary deletion loses its reclamation cursor and leaks the rest of the chain** (`fat.c:973`, `:562`).
   - **Fix:** keep ordinary deletion's reclamation state in volume-owned storage and drain it before a clean unmount, with exactly-once accounting.
   - **Test:** a multi-cluster file.

**Rules.** The same as amendment 11. Write the report to `build/codex/fx-dosperf13-report.md`.

## Amendment 13 (2026-10-30 18:25, lead): review of round 13, round 14 in the same worktree; round 13 is not merged

Round 13 (`583b7d3d0`) is reviewed (`build/codex/fx-dosperf10-review-1817.md`). Its second finding is a regression that round 13 introduced, so round 13 is **not merged**: the Beta line keeps round 12. Continue in `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosperf10` on the branch head, effort `xhigh`. This round still does not block the Beta.

1. **P1: a drain can strand an admitted shrink at exact exhaustion** (`dos_save.c:382`, `:144`). Credit admission recalculates the whole promise plus two fresh markers after a drain has consumed one, and coalesced writes do not retire credits.
   - **Fix:** account for active, frozen and future markers explicitly, spending existing reservations as markers are emitted, and retire unused credits when a coalesced publication completes.
   - **Test:** an already-buffered directory sector, an interruption at phase 6, a drain, then an immediate exhausted close.
2. **P1 (regression of round 13): retrying a deletion before its first unlink publication runs reclamation twice** (`fat.c:1771`, `:1817`). `v->deletion` is installed before the unlink. EAGAIN leaves the entry visible, a later delete completes the old intent through `writable()`, then starts another reclamation on stale state, and `reclaim_tail()` revokes writes.
   - **Fix:** cancel and release the deletion page and credits on any error before the unlink is published, and keep resumable state only after publication.
   - **Test:** EAGAIN before the first short-entry write, followed by an ordinary delete Retry.
3. **P2: replacing a handle can erase a pending shrink's owner and leak its reservation** (`vfs.c:2375`, `:1061`, `dos_save.c:329`).
   - **Fix:** `vfs_dup()` onto a target that holds a pending shrink must finish it or transfer ownership.
   - **Test:** dup over the last reference of a shrinking file, then close.

**Rules.** The same as amendment 12. Write the report to `build/codex/fx-dosperf14-report.md`. Run the complete filesystem suite and read its SUMMARY.
