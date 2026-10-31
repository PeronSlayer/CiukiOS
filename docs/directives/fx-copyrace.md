# fx-copyrace: the 60 MiB COPY replays wrong bytes once under host load

- **Written:** 2026-10-30 14:48 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **A data-integrity defect: blocks the Beta image until it is explained.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-copyrace`, branch `wt/fx-copyrace` from `wt/integ11b` (`820f70eac`). It contains fx-dosperf amendments 1–8 and fx-lfn rounds 1–4, but not fx-dosperf10 or fx-lfn2.

## Evidence

At 14:30, on a heavily loaded host, the lead's H57 run of `wt/fx-lfn2` (integration 11b plus fx-lfn amendment 4) failed. Both logs are in `build/codex/evidence/`:

```
H57 boot space-copy: exit=-6 …
H57 SPACE copy=60MiB amplification=bounded real_space=available
H57 CAPACITY hits=35 drained=35 hard_cap=3520 …
unified_ifs_cpu: tests/host/dos/unified_perf_test.inc:442: void perf_cleanup(void): Assertion `data[i]==0x5a' failed.
```

- **The failing check.** The replayed `C:\GROW.DAT` held a byte other than the 0x5A pattern the copy wrote. The disk is in memory (`perf_disk`), so no file is shared between runs.
- **It does not reproduce on demand.** At 14:47 the same focused test (`run_unified_file.sh --dosperf-only --space-only`) passed twice on the same tree. fx-lfn2's own sandbox runs passed too.
- **The suspicion.** A timing-dependent race between the DOS writer, the capacity drains (35 per run), the lazy commit and the replay. It may predate fx-lfn2. Under load it surfaces as wrong data after a replay, which in a real DOS Box would be a corrupted game file.

## Scope

1. **Reproduce.**
   - **What to run.** Run the space-copy case many times, for example 50+, under artificial host load: parallel CPU burners, `nice` contention, and seeded random sleeps injected at the writer/drain/commit boundaries through existing test hooks or new deterministic ones.
   - **Where.** On this base and on `wt/fx-lfn2` (`/home/peronslayer/Desktop/CiukiOS-wt-fx-lfn2`; read only, don't edit it).
   - **What to record.** The failure rate on each, the first wrong offset, its expected and actual bytes, and which journal record or batch wrote them.
2. **Find the race,** with file:line. Candidates: a frozen batch retried after a drain whose offsets were already advanced; a lazy-run commit concurrent with an append to the same sector; the resident 64 KiB VM read cache (amendment 5) serving a stale sector across a drain; replay ordering between batches.
3. **Fix it,** with a deterministic regression that forces the interleaving through hooks, not timing. Keep amendments 1–8's guarantees, and do not weaken an assertion.
4. **Tests.** Run sequentially with `nice -n 19` and leak detection: H57 `--deice` and `--dosperf-only`, the file API, saves, desktop C, identity, the dosvm section and `scripts/test/host_fs_tests.sh`. If `wmake` cannot run, use `--fork-artifacts=/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/host/dos/h57/fork-a` and say so. Then run the stress loop again and report zero failures over the same count.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-copyrace-report.md`.

## Lead decision (2026-10-30 15:53): one unexplained failure, diagnostics merged, block turned into a sentinel

The single failure at 14:30 did not recur:
- 150 loaded copies across integration 11b and fx-lfn2, with seeded sleeps at the writer, capacity, commit and replay boundaries and CPU burners;
- new deterministic audits of all 11 physical write/barrier stops and of the full-capacity EAGAIN/refill/retire/replay case;
- the lead's two focused reruns at 14:47.

No production cause was found.

**Decision.**
- **What merges.** The diagnostics and audits merge into integration 11b: test-only changes, plus the shared `client_desc` declaration glue.
- **Every later run carries the evidence.** From now on every H57 run on every line reports a replay mismatch with its offset, logical LBA, journal header offset, batch ordinal and journal byte.
- **The block becomes a sentinel.** The Beta-image block is lifted, with a standing rule: any recurrence of a replay data mismatch, in a host suite, a calibration or an acceptance run, blocks the image again and reopens this directive with that evidence.

## Reopened 2026-10-31 06:37 (lead): two recurrences on the Beta line

The sentinel tripped twice on the Beta line after fx-dosvm-beta1, fx-fatwindow, fx-dpmi21 and fx-irqstack were merged:
- **Lead verification of wt/fx-irqstack merged with the Beta line** (`build/lead-scratch/verify-irqstack/h57.log`). H57 `space-copy` exited -6, and the replay read zeros from offset 28,708,864 to the end.
- **The irqstack agent's rerun on the same tree**, 1 of 6 space-only runs. The replay lost `C:\GROW.DAT` entirely. The log is `/home/peronslayer/Desktop/CiukiOS-wt-fx-irqstack/build/codex/evidence/fx-irqstack-merge-space-copy-grow-dat-missing.log`.

The H57 harness binary is byte-identical to the Beta line's (`a11938886`), where 36 of 36 runs passed. So the failure rate is low, and the cause is already on the Beta line.

**Lead hypothesis, to check first.** fx-dosvm-beta1 item 1 added a FAT sector window for logical providers: the DOS VM's private disk. fx-fatwindow then moved it to an allocation owned by `dos_file_volume` (see `docs/validation/fx-dosvm-beta1.md`). The window is valid only for the write sequence and media generation it was read under. A path that changes FAT sectors on the provider without advancing `fat_seq` would let fat.c read a stale FAT, which would lose a chain (the file) or truncate it (the zeros):
- journal replay;
- the save store;
- a lazy-run drain;
- the dos_save commit;
- any raw sector write.

Audit every writer of the provider against `blkdev_fat_changed`/`fat_seq`. Then confirm or refute the hypothesis with a deterministic interleaving test before anything else.

The image stays blocked until this is explained and fixed. The implementer is a Claude agent while Codex is out; scope and rules are unchanged.

## Lead decision 2026-10-31 08:43: host memory fault, block lifted, journal check merged

Round 2 refuted the FAT-window hypothesis:
- every provider writer advances `fat_seq`;
- 1,188,271 window hits across a full H57 run were all fresh.

It found no software race:
- the run is deterministic: 200 runs gave the same SHA-256 of the whole disk handed to the replay;
- each failing log matches a passing run up to the replay, including `committed=126010368`;
- one flipped bit in the committed journal reproduces each failure line for line: offset 57,568,868 gives the zeros from 28,708,864, and offset 1,546 gives the lost `GROW.DAT`;
- 775 reruns passed, 96 of them under load with the new check.

Both failures fell between 05:50 and 06:10, while six QEMU calibrations ran and the host swapped to zram. The same window had an unreproducible linker relocation error and a QEMU TCG segfault (see memory note on host read instability, 2026-10-28).

**Decision.**
- The cause is recorded as a host memory fault under load, not CiukiOS code, and the Beta-image block is lifted.
- The H57 harness journal check merges. It compares the committed journal bytes before the simulated crash with the disk before the replay, and asserts a full replay. So every future recurrence names its class itself:
  - a changed byte means the host;
  - a short replay of an unchanged journal means a journal bug;
  - wrong data after a full replay means a FAT/IFS bug.
- The owner is advised to test this workstation's RAM offline (memtest86+).

## Reopened again 2026-10-31 10:38 (lead): a short replay of an unchanged journal

The H57 journal check caught a genuine durability failure in beta-img5's chain (`hard-cap-2048`), after the same code had passed in the batch worktree:
- `H57 JOURNAL committed=12610560 ... changed_bytes=0`;
- `H57 REPLAY validated=3594752`.

The replay stops exactly at the committed frontier of a `lazy-defer reason=capacity` event. By the check's own classification, this is a journal or replay bug, not the host.

**Consequence.** The 08:43 attribution of the two earlier recurrences to host memory is withdrawn until they are re-examined against this interleaving.

**Hypothesis.** A frozen batch's CSCOM marker carries `previous` and a digest from freeze time, while a capacity drain or a synchronous commit advances the frontier before that batch is written and retired.

The image is blocked again. The implementer is the same Claude agent.

## Lead decision 2026-10-31 12:38: host memory corruption confirmed, block lifted, round 3 test checks merged

Round 3 (`docs/validation/fx-copyrace.md`, "Round 3") refutes the marker hypothesis of 10:38:
- **The code.** A batch's marker takes its frontier and hash at freeze (`dos_save.c`). They change only at that batch's retire, at `save_commit` (which a buffered journal never reaches), or at open. `dos_save_freeze` returns `-FS_EAGAIN` while a batch is being written.
- **Deterministic test.** `snapshot_commit_during_writeback_test` attempts every interleaving named at 10:38 while a batch is being written: synchronous commit, second capture, lazy drain, capacity-rejected write. All are refused with the frontier unchanged, and the power cut that follows replays in full.
- **The data.** The failing journal's hash `8d38b2ae…` is the journal every passing `hard-cap-2048` run produces. Those exact bytes replayed in full in 544 runs, including 64 with forced swapping.
- **Fault injection.** One flipped bit while the replay reads the unchanged journal reproduces the beta-img5 lines exactly. In this workload every commit marker is a lazy-defer frontier, so the stop point only names which batch was misread.

The host shows independent memory corruption. In the boot that ended at 11:03, the kernel log has btrfs metadata `checksum verify failed` on both mirrors with the same wrong value (`wanted 0xf6771b79 found 0xafbe01e8`), which made the filesystem read-only. The device counter now reads `corrupt 4`. Identical bad mirrors mean the block was already wrong in memory before it was written.

Decision:
1. **Block.** The image block is lifted.
2. **Merges.** The round 3 test checks are merged:
   - the reopen assertion in the saves fixture;
   - the deterministic writeback test;
   - H57's second replay with `class=transient` or `class=deterministic`.
3. **Reading H57 failures from now on:**
   - `changed_bytes>0` or `class=transient` is the host;
   - `class=deterministic`, or a full replay with wrong data, is a CiukiOS bug and blocks the image.
4. **The workstation.** Its RAM must be tested (memtest86+) before acceptance or calibration evidence from it is trusted on its own. Until then, any single failure is rerun before it counts.
