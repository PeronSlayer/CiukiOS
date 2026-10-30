# fx-audioevid: digital sound start is recorded in every boot, not only the verbose one

- **Written:** 2026-10-30 10:46 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`. **Priority: the acc-dos cases of the 1.0 Beta.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-audioevid`, branch `wt/fx-audioevid` from `wt/integ11b`.

## Finding

The wolf3d gameplay calibration on QEMU (image `90e64163…`, run `df0a1a68`) reaches play and fires the pistol. The SB16 plays: the serial log has `[vm-audio] vm=1 cadence blocks=4 … underruns=0`, then `cadence blocks=12 … irq_latency_avg_us=1109`. Yet the run's `digital` check fails, because no `[vm-audio] vm=… attach=…` line and no `play_dma=` line ever appears.

**Cause (lead reading).** In `src/kernel/vm/dosvm_sb16.c` `dosvm_audio_record()`, everything after the cadence block is gated by `if (!(g_boot.flags & CBI_F_VERBOSE)) { irq_restore(f); return; }`. `CBI_F_VERBOSE` is the boot-log-on-screen boot (loader menu key L), which normal boots and acceptance runs never use. So the attach, reset, version, play and DMA records never appear in a normal boot.

**Consequences:**
- the acc-dos cases' digital-sound check (`scripts/test/dos_games.py` acceptance cases, and the gameplay calibration in `wt/dos-cal`) can never pass;
- a user's ordinary serial or disk log has no evidence that a DOS game's digital sound started.

(Check whether events queued while unattached are ever dequeued or dropped in this mode.)

## Scope

1. **In every boot, record at most:**
   - one attach line per VM;
   - the first DSP play per VM: the `play_dma=` record with rate and units;
   - optionally a first-OPL-activity line, if one exists.

   All further reset, version, play, DMA and state records stay verbose-only. Keep the volume bounded: at most a few lines per VM lifetime, never one per sound effect. The queue must not grow or silently wedge in non-verbose mode.
2. **Contract.** Check the acceptance and gameplay digital checks in `scripts/test/dos_games.py` against the exact record format and adjust them only if needed, keeping the record format stable. Document the contract in the audio or VM design document that describes these records.
3. **Host tests** (the kernel audio and dosvm tests):
   - a non-verbose boot emits attach and the first play once each, and nothing per later play;
   - a verbose boot is unchanged.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - `bash tests/host/audio/run.sh`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`;
  - `discover -s tests/host -p test_kernel_latency.py`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-audioevid-report.md`.
