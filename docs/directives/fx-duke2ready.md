# fx-duke2ready: Duke Nukem II stays on "GET READY" on beta-img9

- **Written:** 2026-11-01 21:03 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-duke2ready`, branch `wt/fx-duke2ready` from `wt/beta-img9` (`124cae4fe`).

## Evidence

The promoted Duke Nukem II gameplay calibration was recorded on the Beta image `ee36794b`:
- its steps are `enter: wait 60, x, x, x, s, ret, ret, wait 10`, then `play: up, ctrl`;
- its checkpoint is the in-game HUD, region `[16,338,512,58]`.

On beta-img9 (image `02395c2c`), two QEMU `qemu-t23` explorations both pass every step: run `2cb097f0`, under load, and run `addfd39d`, alone. In both, the checkpoint shows the "GET READY" interstitial instead of the level. Run directories: `/home/peronslayer/Desktop/CiukiOS-wt-beta-img9/build/test-runs/dos-calibration/{2cb097f0,addfd39d}`. The ee36794b reference is `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/gameplay/duke2/`.

beta-img9 is beta-img5 plus these merges:
- **img6 and img7:** fx-dosmem, fx-tmpfile, fx-cpwrap, fx-fstext, the lead glue, fx-war2ret, fx-raptorkbd, fx-jazznp, fx-q3io, fx-verifyinput and fx-hostgreen;
- **img8:** fx-emmhigh and fx-deskfull;
- **img9:** fx-fatscan, fx-q3vbe, fx-fsload and fx-port61.

The suspects are timing changes in the DOS VM:
- fx-port61 changed the DOS VM port 61h bit 4 to toggle once per counter-1 period, from a count-18 power-on state;
- fx-fsload changed the PM INT 21h AH=2Ch fast path and the desktop back-off;
- fx-raptorkbd and fx-war2ret changed CLI regions and 3DAh.

Find out which one.

## Scope

1. **Find the cause.**
   - Compare the serial logs and screens of the two runs with the reference.
   - Determine how Duke Nukem II leaves GET READY: a timed wait (PIT, 61h, BIOS tick or RTC), a fade loop over 3DAh retrace, or a key.
   - Read the game's behaviour from its code if needed. Use the shareware `DN2SW10` installed tree under `build/downloads/dos-titles/duke2-installed` with `ndisasm`, but never copy game bytes into tracked files.
   - Use the host dosvm models (`tests/host/dosvm_test.c`, PIT and 61h tests) to reproduce the wait. A real Duke II run on real hardware leaves GET READY after about 1–3 s.
2. **Fix the emulation so the wait ends at the real-hardware duration, without breaking the fx-port61 guarantees:**
   - BIOS delay loops end at their nominal time;
   - a guest delay never ends early.

   If the cause is a guest-visible timing contract, such as counter 1 or the 61h toggle rate seen from a V86 guest, cite the 8254/ICH documentation for the DOS-VM case. A real chipset toggles REF_TOGGLE at 15 µs regardless of how often it is read.
3. **No QEMU.** The lead reruns the calibration. Run host tests with `nice -n 19`:
   - `scripts/test/host_kernel_tests.sh --dosvm`;
   - the v86 and PIT tests;
   - H57 `--deice`;
   - `tests/host/dos` discover.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-duke2ready-report.md`.
