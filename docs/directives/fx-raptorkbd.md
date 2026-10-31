# fx-raptorkbd: Raptor's Choose Difficulty dialog ignores Enter

- **Written:** 2026-10-31 17:40 by the lead. Implementer: the next free Claude agent, or Codex after 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-raptorkbd`, branch `wt/fx-raptorkbd` from `wt/integ-beta`.

## Evidence

The evidence is the Raptor gameplay calibration diagnosis `a6ac1e89` on Beta image `ee36794b`, under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`.
- **What happens.** With the 120 ms guest-time key hold, the Choose Difficulty dialog takes no Enter. The calibration tried three routes (Right/Left then Enter; Right then Enter; Down to Abort Mission then Enter), and the dialog stays up.
- **What the VM records.** Each make and break is delivered and paced, for example `[dosvm] kbd ... events=2 queued=3 in60=3 int9=0 irq1=3/3/3 data=1c handler=0 vif=0 pm=1 paced=1`, followed by `data=9c`. The game runs in protected mode (`pm=1`), and the BIOS INT 9 never ran (`int9=0`).
- **Earlier images.** Enter on that dialog worked sometimes on `f3fbac42` and `847d5a3b`, and often on `343a6682`. The longer hold made it worse.

## Scope

1. **Read how Raptor reads the keyboard** in the dialog loop. Raptor's source is published (GPL), for example the `dosraptor` reconstruction: look at its IRQ1 hook, key table, and whether the dialog uses the key table, INT 16h or the mouse or joystick. Record the findings in `docs/validation/fx-raptorkbd.md`.
2. **Compare with our delivery:**
   - the protected-mode IRQ1 reflection;
   - chaining to the previous handler (the DPMI 0.9 default protected-mode handler must reflect to real-mode INT 9, which fills the BIOS buffer, so `int9=0` is suspect if the game chains);
   - port 60h and 64h reads;
   - the fx-keyhold pacing (make, break, and the guest-time hold).

   Find why Enter is lost and fix it in the VM, never by game-specific hacks. Check DOOM, Duke3D and Cosmo keep working: write host tests of their patterns if they do not exist.
3. **Tests.** Write a host test of Raptor's handler pattern (from the source, no game bytes) that fails before and passes after. Then run with `nice -n 19`:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/audio/run.sh`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files.
- Write the report to `build/codex/fx-raptorkbd-report.md`.

## Lead decision (2026-10-31 19:56)

The implementer's analysis is accepted. Raptor's protected-mode IRQ 1 handler is correct (`int9=0` is DPMI 0.9 §2.4 behaviour). The key was lost because the F3-44 forced IF delivered IRQ 1 inside the dialog's seven-instruction CLI…STI region, after a 2 ms host deschedule.

Accepted:
- **Traced regions.** A CLI region traced since its own CLI keeps IF clear for up to 64 recovery steps (`DPMI_IF_TRACE_STEPS`).
- **STI.** A pending IRQ at an STI is delivered after the following instruction, as the Intel SDM describes. The two host assertions that described the old "STI is never stepped" rule are updated.
- **0900h.** It does not start a proof, the conservative choice.

The `execution-abi.md` F3-44 amendment is accepted with the merge.

The STI change affects every DOS/4GW CLI/STI loop. The next image's acceptance and the Warcraft II, DOOM and Duke Nukem 3D gameplay replays are its runtime check.
