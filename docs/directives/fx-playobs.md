# fx-playobs: guest sustained-play observer for the Win32 play gate

- **Written:** 2026-11-04 04:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-playobs`, branch `wt/fx-playobs` from `wt/beta-img18`.
- **Source:** beta-img17 acceptance (`93a3ec4d`, QEMU `qemu-t23`): `acc-quake3` is `NOT_RUN` because the play gate integrated by fx-beta-play-gate requires private plan records and guest observations that nothing emits yet. `docs/design/win32-play-gate.md` ("complete guest title telemetry is not yet implemented"; "No guest observer currently emits the new path/CPU records") and `build/codex/fx-beta-play-gate-report.md` (main tree) describe the gap.

## Goal

The gate in `scripts/test/win32_play.py` and the F5/acc-t23 title cases evaluate a Win32 title's sustained play (at least three minutes, `docs/design/win32-personality-contract.md` around lines 1288-1294): FPS, non-silent consumed PCM and underruns, input and progress, peak commit, shims, resource ledger, declared path observations (`case=path ... kind=2d|3d|audio|input|intro|network|exit`) and CPU samples (`case=cpu segment=play pid=<p> busy_ms=<n> elapsed_ms=<n>`), all as `CIUKI_TEST` DATA payloads. Make the guest emit them from real measurements, so that a run on an identified image produces evidence the gate can pass or fail.

## Implement

1. Find the existing guest title observer (the installer-focused one the play-gate report names) and the F5 protocol records it already defines. Extend it, or add the smallest sibling observer the existing test-mode selector (fw_cfg `opt/it.alcybercloud.ciukios/test`) can enable, to measure for the observed process over the declared play interval:
   - presented frames per second from the real presentation path (DirectDraw flips/blits, GDI presents and GL swaps the compositor or the Win32 personality already counts; reuse counters, never estimate from timers);
   - consumed PCM and underruns from the audio service/mixer counters for that process's streams; non-silence from real mixed sample energy, not from buffer submission;
   - input delivered to the process and progress (the workload-defined progress signal the plan declares);
   - scheduled process CPU time (`busy_ms`) over the same interval as `elapsed_ms`, from the scheduler's per-process accounting;
   - peak commit and the resource ledger at exit, from existing kernel accounting;
   - one `case=path` record per declared path, emitted only when that path is actually observed (for example a 3D record only after a GL/D3D context has presented, intro/media only after the media decoder delivered frames, network only after socket traffic by the process, exit only on a natural `ExitProcess` with the expected code).
2. Bounded and cheap: a fixed record budget per process, no per-frame serial output, no allocation or formatting in IRQ context, no effect on ordinary (non-test) boots. Respect the real-time and lock rules of the contracts the touched code cites.
3. Keep the record formats exactly as `scripts/test/win32_play.py` and `win32_evidence.Parser` parse them; if a field must change, change parser, design doc and tests together.
4. Update `docs/design/win32-play-gate.md` to describe the observer as implemented, and remove the "not yet implemented" statements only where they become false.

## Not in scope

The private workload plan (`legacy/local/win32-play/workloads.json`, records `play-01`..`play-11`) is authored by the lead from local media; do not create it, do not add title names, media or commercial executables to tracked files. Do not change the gate's thresholds or the three-minute requirement.

## Host proof

Host tests that drive the real counters through the observer and show: records appear with correct values over a simulated interval; a path record is absent when its path was not exercised; budgets bound output; a test-mode-off boot emits nothing; the parser accepts the produced records end to end (`win32_play.py` on a synthetic plan with zero-hash placeholders is acceptable only as a parser test, never as qualification).

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact QEMU command the lead must run (`acc-t23 --case acc-quake3` on `qemu-t23`). Report in `build/codex/fx-playobs.md`.
