# fx-dosvm-beta1: DOS VM defects found by calibration on the Beta image 343a6682

- **Written:** 2026-10-30 22:59 by the lead. Implementer: a Claude agent (Opus), working the items in order, while Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosvm-beta1`, branch `wt/fx-dosvm-beta1` from `wt/integ-beta`. That branch contains fx-irq0poll, fx-dpmiconf, fx-dpmi16, fx-dpmimem, fx-biomquit and fx-dosreveal.

## Evidence

The calibration agent ran these titles on image `343a6682` (QEMU `qemu-t23`). The run IDs are in `docs/validation/fx-games20-calibration.md`. The run directories are under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/<run>/`, with `serial.log` and captures. The game archives are in `build/downloads/dos-titles/`. They are read-only: never copy their bytes into tracked files.

Each item below is a separate defect class. Fix the class, not the title. Each needs a host reproduction that fails before the fix, and a record or test that names the cause.

## 1. A DOS read must never fail into INT 24h because the host or the VM is slow (highest priority)

**Evidence.** Shadow Warrior gameplay run `f6cf25f5`:
- "Loading sound and graphics", then "Read fault error reading drive C", "Retry, Ignore, Fail?".
- The record: `[dosvm] ifs-fail fn=1108 err=-205 name=SW.GRP dos=30` (SW.GRP is 26 MB).
- At the same time: `[vm-audio] ... ack_max_ms=2001 irq_latency_max_us=2000495`, so the VM was stalled about 2 s while the host was loaded.
- The desktop also showed a "Low disk space" notice.

**Windows 98 model.** VFAT and the IFS manager block the V86 thread until the I/O completes. A slow disk is never reported to a DOS program as a critical error. INT 24h is for media and hardware failures.

**Scope.**
- Find the timeout that produces -205 on the IFS read path (`dos_unified_ifs.c`, `dos_file.c`, the VFS request deadline and pause, `vfs_read_identity_locked`).
- Make ordinary DOS file reads and writes wait for completion, as the native path does. Only real device errors map to INT 24h.
- Check whether the "Low disk space" notice is correct for the VM's C: at that moment, and report.

## 2. IRQ0 must reach the guest at the programmed rate while it executes software interrupts

**Evidence.** Commander Keen 4, runs `b2c2b47c` and `cb99e57e`:
- The AdLib init burst matches the passing `bfb587cd` run: `perf_port 0388 exits=11190`.
- After it, no OPL write ever happens, so there is no `[vm-audio] ... opl_writes` record.
- On the world map, `perf_cost cause=rm_int exits≈30500 us≈760000` per window, and the timer delivers about 80 IRQ0 per second. id's sound code programs 560 Hz.
- fx-irq0poll fixed the same starvation for trapped port polling. This is the software-interrupt path: INT reflection, possibly INT 33h mouse polling.

**Scope.**
- The INT reflection and return path yields to owed timer ticks exactly like fx-irq0poll's I/O burst path.
- Add a `perf_vector` record naming the hottest software interrupt per window.
- Host-model a guest that loops on INT 33h AX=0003h with a 560 Hz PIT. The test fails at about 80 Hz before the fix.

## 3. Keys are lost at dialog boundaries and while a protected-mode guest is busy

**Evidence.**
- Raptor run `a59b7246`, one key per step with wake keys: at Choose Difficulty, Shift then Enter 8 s after the dialog appeared did nothing; at NAVCOM, keys were ignored.
- Terminal Velocity run `1ffafeeb`: Select Mission ignores every key (5 Enters, Up, Ctrl, Esc, Y). The VM is busy in protected mode (`perf_cost cause=switch` about 5,200 exits per window) and never reads port 60h. There are no `irq_wait` records.

**Scope.**
- Add per-VM keyboard records, rate-limited: scancodes queued and delivered, IRQ1 raised and EOIed, port 60h/64h reads, OBF state, and drops.
- Reproduce the delivery path for a protected-mode IRQ1 handler (DOS/4GW and the TV extender) and for a real-mode game that reads key state.
- Fix any loss: a make or break code must never be overwritten or dropped while the guest has not read it. That holds whether IF is clear, an IRQ is in service or the VM is descheduled. A real 8042 keeps its own 16-byte buffer.

## 4. Duke Nukem 3D: IRQ7 stays in service after a DPMI 000Bh/0001h failure pair

**Evidence.** Run `7821e95f`:
- It reaches full screen 13h, then `play_dma=1 hz=11000` and OPL, then the screen goes black.
- The record: `[dosvm] irq_wait ... irq=7 ... depth=2 pc=f000:00000102 ax=0e3a irr=0080 isr=0080`. The game prints through INT 10h AH=0Eh while IRQ7 is in service.
- Before that: `[dpmi] fail fn=000b bx=00000000 ... check=selector` and `[dpmi] fail fn=0001 bx=0000024f cx=00000008 ... check=selector`.
- Then: `cadence merged=1273 if_clear=19160`.

**Scope.**
- Determine what Windows 98's DPMI host returns for 000Bh on selector 0 and for 0001h with that selector, from the DPMI 0.9 specification and the DDK. Then determine which code path in the game's sound library depends on it.
- Fix the host conformance, or the IRQ7 EOI or in-service accounting that leaves ISR bit 7 set.

## 5. Jazz Jackrabbit: #GP stops the VM

**Evidence.** Run `739f5e99`: `[dosvm] lifecycle stage=stop vm=1 generation=7996 reason=2 vector=13 eip=000f104c`, with no `[dpmi]` record. fx-dpmi16 changed the earlier failure into this one.

**Scope.** Reproduce it, find the faulting instruction and its context, and fix the conformance gap.

## 6. Terminal Velocity: 0500h still reports more than 0501h can allocate

**Evidence.** Run `1ffafeeb`:
- `[dpmi] fail fn=0501 bx=00000162 cx=01621000 ... check=memory_pool`;
- `[dpmi] memory ... reported=0176b000 largest=0161f000 free=0161f000`.

fx-dpmimem was meant to make 0500h and 0501h agree.

**Scope.** Find the remaining path where the reported figure exceeds the largest allocatable block, and fix it.

## Rules

- Research each item first (Windows 98 Resource Kit in `build/rskt/`, the DPMI 0.9 specification, the DDK, DOSBox and Bochs sources) and record the sources in `docs/validation/fx-dosvm-beta1.md`.
- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19` and leak detection:
  - `bash scripts/test/host_kernel_tests.sh --dosvm`;
  - `tests/host/audio/run.sh`;
  - H57 `--deice`;
  - `run_file_api.sh`;
  - `run_persistent_saves.sh`;
  - `test_kernel_latency.py`.
- Write the report to `build/codex/fx-dosvm-beta1-report.md`, one section per item. The lead reruns the titles on QEMU.
