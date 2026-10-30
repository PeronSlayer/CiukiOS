# fx-wackyopl: Wacky Wheels' music setup finds no FM chip

- **Written:** 2026-10-30 12:53 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-install-wacky and acc-dos-wacky (Beta acceptance).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-wackyopl`, branch `wt/fx-wackyopl` from `wt/integ11b` (`4f776c20c`). That base contains fx-gameport amendment 4, whose OPL change charged modelled ISA time to OPL reads; it did not fix this.

## Evidence

The Wacky Wheels shareware (`build/downloads/dos-titles/1wacky.zip`, a read-only local download; never copy its bytes into tracked files) was calibrated on image `b4221412…`, run `eeadf814`. Files in `build/codex/evidence/`:
- `wacky-eeadf814-serial-1100-1420.log`;
- `wacky-eeadf814-vm-audio.log`;
- the screens `26-*` and `29-*`.

- **What fails.** In SETUP's sound setup, the music device SoundBlaster shows the red box "Unknown Music error code. Press a key...", and so does AdLib.
- **What works.** The sound-effects device SoundBlaster, four voices and 8-bit mixing are accepted; the DSP plays (`[vm-audio] play_dma=1 hz=11000`).
- **No music ever plays.** There is no first-OPL record, so no key-on was ever written.
- **What happens at each music choice.** In exactly one perf window the VM drops to real mode and idles through INT 28h, then the box appears:
  - SoundBlaster: `exits=2560 gp=2559 pm=3 busy_pm=35 idle_28=426`, `perf_cost cause=rm_int exits=1278 us=40406`;
  - AdLib: `exits=2877 … idle_28=479`, `rm_int exits=1437 us=44584`.
- **What the logs cannot show.** The OPL ports (220–223, 228–229, 388–38B) are io_hot_port fast-path ports (`dosvm_io_burst.inc`), so perf_port does not count them and the register sequence is not logged.

**Real hardware and Windows 98:** an AdLib or SB with OPL2/OPL3 at 388h, or Windows 98's DOS box with the SB16 driver, passes the standard detection:
1. reset timers (reg 4 = 60h, then 80h);
2. read status, expecting top 3 bits 0;
3. reg 2 = FFh, reg 4 = 21h;
4. wait at least 80 µs;
5. read status, expecting E0h & status = C0h.

DOSBox passes the same.

## Scope

1. **Find what the game's music code does.** Extract the archive into a scratch directory under the worktree's `build/` and identify SETUP's music driver and its detection. Candidates: the program itself, a separate driver file, or a library such as MIDPAK/DIGPAK, the Apogee Sound System, or the game's own. Disassemble only what you need, e.g. with `ndisasm` (`apt` is not available; use what the host has, or a Python disassembler under `build/`). Record:
   - which ports it uses;
   - the exact detection sequence;
   - how it waits (port-read loop, PIT, INT 8 ticks, BIOS 1Ah, INT 15h 86h);
   - why it reports an error code it doesn't know.

   Also explain the real-mode drop with INT 28h idling at the choice: a spawned child, a TSR driver load, or a real-mode callback.
2. **Reproduce in a host test.** Write an independent probe (no game bytes) that performs the same detection, in the same CPU mode, through the same path (V86 trap path and io_burst fast path, both OPL aliases 388h and 228h), with the same wait method. It must fail before the fix.
3. **Fix the class.** The OPL timer and status emulation must pass every standard detection however the program waits: port-read delay loops, PIT polling, INT 8 tick counting, INT 15h 86h and BIOS waits, including while the VM idles via INT 28h or HLT.
   - The fast path must charge the same modelled time and apply the same status logic as the trap path.
   - Check OPL3 detection (status bits for OPL3 vs OPL2) against the YM3812/YMF262 datasheets and DOSBox.
   - Record sources.
4. **Tests.** Run sequentially with `nice -n 19` and leak detection:
   - the new probe;
   - the dosvm section of `scripts/test/host_kernel_tests.sh` (OPL detection and timer pacing tests included);
   - `tests/host/audio/run.sh`;
   - `tests/host/joystick/run.sh`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-wackyopl-report.md`, with the detection sequence found, the cause with file:line, and before and after results. The lead reruns Wacky Wheels on QEMU.

## Amendment 1 (2026-10-30 13:49, lead): two OPL timer findings, as fx-oplfix

Round 1 is merged into integration 11b (`342136fce`). The review (`build/codex/fx-quakeopen-wackyopl-review-1344.md`) found two P2 defects that predate it. Wacky Wheels' music error itself is fx-dpmilock.

- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-oplfix`, branch `wt/fx-oplfix` from `wt/integ11b`.
- **Implementer:** Codex `gpt-6.1-sol`, effort `medium`.

1. **A counter write applies the new period to elapsed cycles** (`dosvm_opl.c:107`). Registers 02h/03h replace `period` without first updating the running timer.
   - **Fix:** call `opl_timer_update(t, now)` before replacing the period, keeping the current cycle's deadline: reload happens on overflow, as in YMF262 and DOSBox.
   - **Test:** change a running counter after several unobserved overflows, reset, and check the next overflow time.
2. **An audio snapshot can pair a fresh status with a stale timer timestamp** (`dosvm_sb16.c:850`). `dosvm_audio_info()` copies `flag_us` before `dosvm_opl_status()`, which can discover the overflow.
   - **Fix:** read the status first, inside the same IRQ-protected section.
   - **Test:** an expired timer whose first observation is the snapshot.

**Rules.** Run sequentially with `nice -n 19` and leak detection: the dosvm section, `tests/host/audio/run.sh`, `tests/host/joystick/run.sh` and `test_kernel_latency.py`. Write the report to `build/codex/fx-oplfix-report.md`.
