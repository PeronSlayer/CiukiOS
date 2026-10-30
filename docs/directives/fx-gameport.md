# fx-gameport: a DOS game without a joystick starts as on a PC with an empty game port

- **Written:** 2026-10-30 02:18 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-gameport`, branch `wt/fx-gameport` from `wt/integ11b` (`dfc94cd90`).

## Evidence

DOS calibrations on QEMU, image `d12a0978…`, desktop DOS Box with no joystick attached. Run `1bfc8803` (biomenace); captures in `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/biomenace/` (steps 13–28).

- **Bio Menace hangs.** The installed tree is byte-identical to the reference. `BMENACE1.EXE` stays on its startup screen, "Initializing...Please Wait", for 17 minutes: the memory fields still show `xxxxx` and keys are ignored.
- **It polls the game port.** `[dosvm] perf` shows the VM reading port 201h about 10,000 times per record, with the axis bits always 1.
- **A sibling game starts.** Commander Keen 4 (a related id engine) starts normally on the same image.
- **Cosmo starts very slowly.** Cosmo's Cosmic Adventure takes about 8 minutes from `COSMO1.EXE` to its first screen; PIC and PIT exits dominate, at 74 % busy.

**A real PC.** On a PC with no joystick, or with no game port, port 201h reads back with the axis one-shots never timing out: the axis bits stay 1 and the button bits read "not pressed". Games detect this with a bounded loop and continue. Windows 98 leaves 201h to the hardware, or to VJOYD when a joystick driver is installed. Reads are cheap; they are not a trap per read.

## Scope

1. **Find why Bio Menace never leaves the loop.** Read its start-up joystick and timer code: the pinned shareware archive from `scripts/test/dos_games.py` (title biomenace), used as host test input only and never copied into tracked files. Also read the id engine's `IN_Startup`, `INL_StartJoy` and `INL_GetJoyAbs` (Keen and Wolf3D source releases) and the existing joystick emulation (`src/kernel/vm/`, the f1-113 RC model, `dosvm_client.c` joystick routes).
   - Determine what the loop waits for: an axis bit change, a PIT count, a button bit, or a count limit that never arrives because each read costs a VM exit.
   - Compare with what a real absent game port returns.
2. **Fix the class.**
   - **No joystick attached:** 201h behaves exactly like an absent or empty game port on real hardware, in values and in timing relative to the PIT.
   - **Cost:** a tight polling loop stays bounded. Use an in-kernel fast path or batched exits, and measure exits per second.
   - **Attached joystick:** keep the existing RC timing.
3. **Cosmo's start-up time.** Measure the PIC and PIT exit cost in the host model with the access pattern seen above. Reduce it if a fast path applies (for example a PIT read latch or counter fast path), and report the per-access cost.
4. **Host tests:**
   - an id-engine-style joystick detection loop with no joystick terminates within its bound, in bounded VM time;
   - the existing joystick and RC tests stay green;
   - a PIT and PIC polling microbenchmark records before and after figures.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - `bash tests/host/joystick/run.sh`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`;
  - `discover -s tests/host -p test_kernel_latency.py`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-gameport-report.md`.
