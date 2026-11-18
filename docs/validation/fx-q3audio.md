# fx-q3audio: audio cuts at the Quake III lease return

Status: host-tested on 2026-11-18. The T23 records to check are listed at the end.

## Evidence

The evidence is a private trial log from the morning of 2026-11-18, on the image whose update identity starts with `5f238c27`. The log is not copied here. Only the `[audio]`, `[3d]`, `[cpu]`, `[display]`, `[savage-ddx]`, `[sched]` and `[win32]` records were read.

- The log has five `[audio] transport underrun` records. All five carry `task=desktop stretch_ms=161..174` and `gap_us=172063` or `174611`. Each one comes straight after `[savage-ddx] step=leave_vt mode=277|279 error=0 state=5`. That record is followed by `[display] mode_path mode=280 path=native-return` and then `present_lease=revoke`. The sequence repeats at every Quake III lease return: the game's exit, and each `vid_restart` (800x600x32 -> 1024x768x16 -> 960x720 ...).
- The lead was already at the maximum (`lead_periods=30`, 30 x 256 frames at 48 kHz = 160 ms; the AC'97 ring is 32 periods = 170.7 ms). A stall of 161-174 ms exceeds any lead this ring can hold.
- Between the returns, including about 90 s of continuous play from `mesa open` to `mesa close`, there is no underrun. The `running` records show display-watchdog stretches of 10-20 ms (one `[kernel] stretch_max_ms=61` in `memset`). These fit inside the lead.
- `[3d] tasks` shows the desktop process with 15-160 ms/s of user time during play. That time is preemptible, so it cannot hold off the device-class audio refill.

## Root cause

The CiukiOS kernel is non-preemptible: the scheduler switches tasks only at a block, at `kpreempt_point()`, or on return to ring 3 (`docs/design/execution-abi.md`, `src/kernel/core/task.c` `kpreempt_point`). The audio refill (`audio-refill`, P_DEVICE, audio class) therefore waits for any kernel stretch to end.

The desktop task returns the lease through this chain:

1. `display_present.c` `revoke()`.
2. `display.c` `display_set_impl()`, on the `native-return` path.
3. `provider->end()`, which is `s3savage/platform.c` `savage_display_end()`.
4. `savage_ddx_close()`, the upstream `SavageLeaveVT` -> `SavageWriteMode`.

After 3D, CR66 bit 0 is set, so `SavageWriteMode` calls `SavageGEReset`. In xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src/savage_driver.c`), `SavageGEReset` (lines 4369-4440) runs `usleep(10000)`, then per round two `usleep(10000)` around the reset pulse and one more after `DEST_SRC_STR`, plus `usleep(10000)` for each failed round. The total is 40 ms for one round and 160 ms when three rounds fail. The trial's 161-174 ms matches the second case.

The fx-q3front port turned `usleep` into `platform_delay`: a busy wait in udelay steps of at most 1000 µs, with no safe point. The whole GE reset therefore ran as one kernel stretch, and the refill could not run.

Upstream, `usleep` suspends the calling thread ([POSIX usleep](https://pubs.opengroup.org/onlinepubs/7908799/xsh/usleep.html)): the X server sleeps and the sound path keeps the CPU.

This is a defect class: "upstream sleeping waits ported as busy waits without a safe point". The members are:

| Site | Upstream wait | Before | After |
| --- | --- | --- | --- |
| `s3savage/platform.c` `platform_delay` (Savage DDX `usleep`: LeaveVT/EnterVT/ScreenInit, GEReset, ResetBCI2K) | usleep 10 ms steps | busy, no safe point | `hw_delay_us`, a safe point every ≤1000 µs |
| `s3virge/driver.c` `sv_delay` (ViRGE DDX `usleep`, s3v_accel.c/s3v_driver.c 10 ms) | usleep | busy, no safe point | `hw_delay_us` |
| `s3savage/owner.c` `hw_delay` (2D/3D engine waits, engine-DDX GE reset; render3d job waits on the display worker) | usleep / DRM_UDELAY polls | safe point only while initializing | `kpreempt_point()` after each 500 µs step, except during probes (their timing stays uninterrupted) |

The other drivers' delay services (`radeon2d`, `chipshiqv`, `tdfx`, `riva128`, `s3legacy`, `vmwaresvga`, `nv2d`) call `udelay` directly. That bounds each call to 1000 µs, and a longer request fails with -EINVAL instead of busy-waiting. They are outside this class. Whether their caller loops have safe points is left for a follow-up audit.

## Decision and fix

- `src/kernel/include/ciuki/hw_delay.h` adds `hw_delay_us(us, step, checkpoint)`. It waits the whole interval in udelay steps of at most 1000 µs (50 µs with IF=0). Before each step and after the last, it runs the caller's transaction check. After each step it calls `kpreempt_point()`, which does nothing with IF=0 or under a preemption hold. This meets the f0-42 contract (`docs/design/win98-class-resource-management.md`, R1: at most 1 ms between safe points, "display/firmware handoffs" explicitly audited; R3: "remove software stretches" rather than grow the lead).
- The fix keeps busy steps instead of sleeping. Upstream's `usleep` sleeps, but the kernel has no reliable "scheduler running" predicate for every boot-time caller of these services, such as the 2D start in the init context. A safe point already gives the refill the CPU. The cost: when a CPU-bound task of the desktop's own level is ready, the return shares the CPU round-robin and can take up to twice its wait (the replay shows 320 ms instead of 160 ms). That stays far inside the DDX transaction bound of 4.5 s. A sleeping variant would need a separate reviewed change.
- The audio lead is not changed. The f4-31/f4-32 lead policy and the f0-42 R3 resolution stay as they are.
- New evidence: `[savage-ddx] step=leave_vt|enter_vt ... state=%d waited_us=%u points=%u` reports the upstream wait time of the VT step and the safe points offered during it.

Windows 98 comparison: WDM audio mixes in the kernel (KMixer) above the port-class driver, and the hardware buffer is refilled from the driver's interrupt and DPC path, independent of the display driver's mode set. See [Kernel-Mode WDM Audio Components](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/kernel-mode-wdm-audio-components), [Windows 98 Support for WDM Audio](https://learn.microsoft.com/en-us/previous-versions/ff539253(v=vs.85)) and [Wave and DirectSound Components](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/wave-and-directsound-components). In CiukiOS the refill is a device-class task woken by the AC'97 interrupt (f0-42 amendment f1-90). Its guarantee therefore depends on R1 safe points, which this fix restores on the display return path.

## Tests

- `tests/host/t23_q3audio_return_test.c`, run by `tests/host/test_kernel_latency.py` `test_scheduler_and_sampler`. It runs the production scheduler, sync, cpustat and `hw_delay_us`, with modeled AC'97 periods, a CPU-bound game, the desktop's kernel-mode LeaveVT running the SavageGEReset waits, and the audio refill. The negative control is the fx-q3front loop verbatim.

  | Scenario | Control | fx-q3audio |
  | --- | --- | --- |
  | 3 failed rounds (160 ms), lead 30 | 1 underrun, refill gap 161 ms | 0 underruns, gap 2.45 ms |
  | 1 clean round, lead 8 | gap 40.8 ms | gap 2.45 ms |
  | 5 failed rounds (240 ms), lead 30 | 1 underrun | 0 underruns |

- `tests/host/savage_platform_test.c` case 2 (LeaveVT after 3D), run by `tests/host/test_savage_ddx.py`. Busy wait between safe points must be ≤1000 µs, and the `waited_us/points` record must be present. Against the old `platform.c`/`owner.c` it fails with `LeaveVT busy wait without safe point: max_gap_us=40000`.

## What only the T23 can confirm

Play Quake III with sound, change the resolution twice (`vid_restart`) and quit. Check these records:

- No `[audio] transport underrun|late-grow|recover-stop` after any `[savage-ddx] step=leave_vt`. `halts`/`underruns` stay unchanged across the returns.
- `[savage-ddx] step=leave_vt ... waited_us=N points=M`, with M ≥ N/1000. N is about 40000 for a clean GE reset and about 160000 when rounds fail.
- `[audio] transport running ... stretch_ms` stays at or below about 20 at the returns, instead of `task=desktop stretch_ms=161..174`.
- `[display] mode_path mode=280 path=native-return result=0` and `present_lease=revoke ... result=0` are unchanged. Time the return: the screen must come back in well under 1 s.
- Residual, not fixed here: the display-watchdog stretches of 15-20 ms and one 61 ms `memset` stretch during play (`[kernel] stretch_max_ms=61 task=display-watchdo eip=...`). They fit inside the 160 ms lead but break R1. Their call site needs a stretch EIP with the caller.

## Display worker CPU during play (second trial log, `[3d]` records)

The `display-watchdog` task is the worker that runs the game's OpenGL/DRM jobs (`core/display.c` `watchdog_main` -> `core/render3d_transport.c` `w32_render3d_poll` -> `savage3d_owner.c` `mesa_control`).

Across 102 gameplay seconds:

- Its CPU per second follows the game's DRM control time: medians 172.5 ms and 165.4 ms.
- Of that time, PIO BCI word writes take 98 ms and the command verifier 40 ms.
- In seconds without frames it uses 0.6 ms, which is the watchdog's own cost.

PIO is the upstream policy for this chip: xf86-video-savage 2.3.9 `savage_driver.c:1599-1604` ("DMA is not supported on SuperSavages"), and Linux `savage_bci.c:758-763` (no command DMA on Savage3D/MX/IX).

The desktop process used a median 186 ms/s during play. It is not traced here and is the open item for the Win98 "desktop idle under a full-screen app" model.

## Audio fixtures made stale by fx-duke3dsvga

Commit 5db7eaab6 made `events_due` and `render` stop at an epoch the slot has not been reset to. `vm_late_unit_test.c` and `vm_midi_port_test.c` reset slots without setting `epoch`, so the `late-unit` and `midi-soundfont` groups failed. Production resets at the live epoch. The fixtures now do the same, and `tests/host/audio/run.sh` reports groups=17 failed=0.
