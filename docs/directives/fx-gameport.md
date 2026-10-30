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

## Amendment 1 (2026-10-30 03:35, lead): Bio Menace stays inside its timer handler

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-gameport2`, branch `wt/fx-gameport2` from `wt/integ11b` (`4e3cfab90`). That base contains fx-gameport.

**QEMU capture**, image `a41f1240…`, about 2 min after `BMENACE1.EXE` starts, at the "Initializing" hang. The file is `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/biomenace/12-sound-setup-3.hmp.txt`.
- **Registers.** 10 `info registers` samples, 1 s apart, all in V86 (VM=1, IF=1, CPL=3):
  - CS:IP = `2b91:00A0` in 9 samples and `2b91:0070` in 1;
  - DS=`3a42`, ES=`0070`, SP=`FFAE`, EAX=EBX=`04A9`, ECX=`FFFF`.
- **INT 8 vector** (0:0020h): `2b91:0049`.
- **The clock words** DS:D3B4h/D3B6h (DS=3a42, linear 477D4h) read `0000 0000` at two reads 5 s apart.
- **IRQ0 is delivered and acknowledged.** The `[dosvm]` records show:
  - first, port 201h exits=10004 (the axis loop, which ends) and timer=301;
  - then timer=1576 and port 20h (EOI) exits=1799, busy_pm=660, and no more 201h.
- **Where the CPU is.** If `2b91:0049` is the handler at load-module `1A4C9h`, the load module starts at linear 11490h. Then `2b91:00A0` is load-module `1A520h`, inside the second timer handler (`1A51Bh`), and `0070` is `1A4F0h`.

**Required:**
1. **Analyse statically.** Use the decompressed load module you already analysed for round 1, in ignored scratch only. Disassemble `1A4C0h`–`1A5A0h` and every routine they call, and use the captured registers to determine:
   - which loop the CPU is in;
   - what it waits for: a port (61h, 40h–43h, the OPL status at 388h, the SB DSP at 22Xh), a memory flag, or a count in CX;
   - why the clock at D3B4h never increments (wrong DS, or the increment is never reached);
   - whether the handler is re-entered by the next tick.
2. **Compare with real hardware and DOSBox.** Determine what a real PC (AdLib or Sound Blaster at A220 I7 D1, as BLASTER is set) or DOSBox returns for that wait, and find the CiukiOS emulation that differs: OPL3 timer and status flags, SB DSP, PIT readback, PPI port 61h, or PIC ISR/IRR state with nested IRQ0.
3. **Fix the class** in the VM device emulation and add a host regression: an independently written fixture with the same wait pattern.
4. **Cosmo's slow start.** If the same mechanism explains it, record that too.
5. **Validation.** Update `docs/validation/fx-gameport.md`. The lead validates on QEMU.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the joystick, dosvm-section, kernel audio (`tests/host/audio/run.sh`) and kernel latency tests, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-gameport2-report.md`.

## Amendment 2 (2026-10-30 05:51, lead): IRQ0 must not starve the guest when the VM runs slowly

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-gameport3`, branch `wt/fx-gameport3` from `wt/integ11b` (`ddbcdd893`). That base contains amendment 1 (catch-up paced from IRET).

**QEMU evidence**, image `4e093628…` (with amendment 1), Bio Menace:
- **Alone on the host** (run 2): it starts. The detection screen shows real figures and "Ready - Press a Key", followed by the Apogee help screen, the title and the Main Menu.
- **With 6 parallel TCG guests** (run `df8dfdf1`): it hangs at "Initializing" for the whole run. CS:IP is 2b92:00A0 in 10/10 samples (the foreground waiting for the sentinel wrap), with about 1,600 timer exits and 1,650 EOIs per perf window.

So amendment 1 helps, but the outcome depends on how fast the VM runs in real time. PIT edges are still owed in host time; when the VM is slow or descheduled, the backlog of owed IRQ0s still consumes the foreground. A real T23 under load (other programs, disk I/O) has the same exposure.

**Required.** Model the timer as DOSBox Staging and Windows 98's VTD do:
- the PIT edges a VM sees advance with the time that VM actually ran, or an equivalent bound;
- the owed-tick backlog for IRQ0 is bounded to a small number (for example 1–2 pending edges), and older edges are coalesced, never delivered back to back;
- the BIOS time-of-day count (BDA 40:6Ch) and the DOS clock stay correct in wall time, by a separate adjustment that does not run guest ISRs repeatedly;
- programs that measure time with the PIT (INT 8 rates, port 40h readback, the id SDL_InitDelay calibration, the Sound Blaster and OPL timing) see a consistent clock;
- audio pacing (fx-w32audio, the VM audio sources) is unaffected.

Research Windows 98's VTD and VPICD timer virtualization (DDK documentation, Resource Kit) and DOSBox Staging's `timer.cpp`, and record the sources.

**Tests:**
- an id-style calibration loop with a guest running at 1/10 and 1/50 of real-time speed, and with descheduled gaps of 50–500 ms: the loop completes and the foreground gets time between every two delivered ticks;
- the BDA time of day stays within one tick per minute;
- the existing timer, PIC, audio and latency tests stay green.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the dosvm section, kernel audio (`tests/host/audio/run.sh`), the joystick tests and `discover -s tests/host -p test_kernel_latency.py`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-gameport3-report.md`.

## Amendment 3 (2026-10-30 09:35, lead): from the Codex review of `2bb414bc8`

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Urgent:** amendment 2 is in integration 11b and in image `90e64163…`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-gameport4`, branch `wt/fx-gameport4` from `wt/integ11b` (`98c90ca7b`).
- **Review:** `build/lead-scratch/fx-gameport3-review-0850.md` on the lead's tree. It is quoted here.

1. **P1: foreground pacing can permanently block a halted VM.**
   - **Where:** `src/kernel/vm/dosvm_pit.c:183` and `dosvm.c:1460`. After IRQ0 completes, a guest that executes HLT before earning its foreground allowance cannot earn the rest while halted. PIT edges coalesce, but none reaches PIC IRR, and monitor wakeups run no guest instructions, so a timer-driven HLT loop stops receiving ticks. This affects V86 and protected-mode delivery.
   - **Required:** distinguish architectural HLT from descheduling and parking. A future timer deadline must wake a halted guest without replaying the backlog.
   - **Tests:** repeated IRQ0 → IRET → HLT with a calibrated TSC, in all six delivery routes.
2. **P2: PIT timing does not follow VM execution, and BIOS/PIT phase drifts.**
   - **Where:** `dosvm.c:2183`, `dosvm_pit.c:231`, `dosvm_bios.c:237`.
   - **The problem:** every descheduled millisecond still generates 1193 PIT clocks, and only IRQ assertion waits for foreground execution. Port 40h counts and INT 8 callbacks therefore show different effective rates under contention. The BDA advances at 0x1800B0 per day while the PIT advances at 1193000/65536 periods per second, about 10 periods apart after an hour, so combined timestamps can go backwards.
   - **Required:** one coherent guest timer timeline for edges and readback, as DOSBox Staging's `timer.cpp` has. Keep the BIOS/PIT phase correspondence. Apply wall-time compensation separately. Keep host PCM pacing independent.
   - **Tests:** mixed INT 8 and count-latch measurements, including the SB/OPL timing users, across slowdown and descheduling.
3. **P2: a masked IRQ0 bypasses the pacing gate.**
   - **Where:** `dosvm_pit.c:201` and `dosvm_irq.inc:65`. A masked edge calls `dosvm_irq_raise`, which stores it in the generic `irq.owed`. `dosvm_irq_release` then moves it to PIC IRR without checking the foreground allowance.
   - **Required:** route PIT-originated deferred requests through one bounded, paced queue, including across mask transitions.
   - **Tests:** this sequence in every delivery mode.

Also add a multi-VM fairness test: two VMs with timer-heavy guests.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the dosvm section, kernel audio, joystick and kernel latency tests, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-gameport4-report.md`.

## Amendment 4 (2026-10-30 10:56, lead): from the Codex review of amendment 3

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-gameport5`, branch `wt/fx-gameport5` from `wt/integ11b`. That base contains amendment 3 (`25c36f7a4`).
- **Review:** `build/lead-scratch/fx-gameport4-review-1049.md`. It found no P1 in the six delivery routes; four P2s remain.

1. **AdLib detection under TSC calibration (highest priority: games may lose music).**
   - **Where:** `dosvm_opl.c:26` ignores `io_us` when the TSC is calibrated, so emulated OPL reads, including burst-retired ones, add no guest time. A bounded AdLib detection loop can finish before the OPL timer expires and report no device.
   - **Required:** charge the modelled ISA access time into the shared guest device timeline, as DOSBox does for OPL reads. Keep PCM pacing independent.
   - **Tests:** calibrated scalar and burst detection through both OPL port aliases.
2. **HLT accounting runs ahead of wall time.**
   - **Where:** `dosvm_pit.c:265` adds whole `g_ticks` milliseconds to the measured execution. Arithmetic gives 66 s in 60 s and the BDA 109 ticks ahead, and `dosvm_bios.c:244` only corrects forwards.
   - **Required:** measure halted intervals with precise timestamps and fractions, excluding execution and parking.
   - **Tests:** repeated non-zero ISR/foreground → HLT cycles against wall time, in all six routes.
3. **Parking boundaries.**
   - **Where:** `dosvm_pit.c:255` advances `guest_at` before checking `fullscreen_parked`.
   - **Required:** synchronize before entering parking, and rebase the halted accounting while parked, before resuming.
   - **Tests:** unsynchronized execution before parking, and park/resume with no clock service in between.
4. **Multi-VM fairness.**
   - **Required:** a production scheduler replay with two timer-heavy VMs, focus changes, asymmetric ISR costs and bounded progress for both.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the dosvm section, kernel audio, joystick and kernel latency tests, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-gameport5-report.md`.
