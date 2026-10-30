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
