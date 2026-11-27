# Savage windowed GL readback and desktop restore

## Sources and implementation decision

- [X.Org Savage `WaitIdleEmpty4`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
  observes engine status with the `0x00e1ffff/0x00e00000` predicate.
- [Linux Savage event emission and completion](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c)
  emits engine WAIT followed by an event tag and polls that tag. Its FIFO
  and event bounds apply to incomplete hardware work.
- [Mesa 7.7 source archive](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  `src/mesa/drivers/dri/savage/savageioctl.c`, `savageSwapBuffers`,
  `savageEmitEventLocked`, `savageWaitEvent`: flush the batch, emit/wait an
  event and then submit the swap. The local upstream copy was read in place
  under the lead checkout's `build/downloads/f7-sources/mesa-7.7/`.
  `savageDDFinish` flushes vertices and commands, then `WAIT_IDLE_EMPTY`;
  `savageioctl.h` implements that as an event with both engine WAIT flags.

CiukiOS already requires both engine idle and the exact outstanding event
before CPU attachment access. Keep that proof and its hang containment.
A completed CPU read window is not pending engine work: elapsed CPU time can
include an interrupt or SMI and cannot prove a device timeout. Runtime
downloads must retain completed pixels and return resumable back-pressure
when their absolute transfer budget expires. Qualification retains its
existing timing gates. Guard mismatches and failed register restoration
remain real errors.

GL's reported site 236 is the combined finish/read error check in
`sdk/win32/opengl32/backend.c`. The production download path separately
failed a completed 128-pixel window after 1 ms, before checking the 200 ms
resumable-transfer bound. `sync_owned_until` then stored `-ETIMEDOUT` in the
context, so the provider's 64 attempts could only repeat the saved failure.
The live log contains successful downloads, no accompanying engine fault,
and subsequent successful fullscreen rendering. This supports the readback
diagnosis; the original log does not identify the individual interruption.
The 1 ms check was also applied to completed guard reads; both runtime
paths now follow the same rule. The counter `waits` is cumulative for the
process, not a count per frame: 65 includes the initial 63 failed retries,
while 69 and 74 include later resumable transfers/presenter contention.
The remaining 1 ms checks in `sweep_sample`, `probe_sample`, `probe_read`
and `sweep_seed` belong to bounded diagnostic/qualification windows; they
are not runtime attachment synchronization. Their timing gates are retained.

Desktop restore must be acknowledged when a complete repaint succeeds.
Waiting for the next heartbeat to observe empty damage queues can miss that
proof when an animated client damages the desktop again. Keep the 2 s
watchdog and require completed presentation after synchronous lease revoke.
Start its deadline with the live monotonic clock, since the event-loop time
snapshot can predate a blocking client operation. Busy revoke retries retain
the original deadline. A failed or partial repaint keeps the watchdog armed.
Publish the successful acknowledgement before diagnostics or client callbacks
can block; the separate watchdog observes the atomic pending flag.

## Verification

Host commands, measured model results and remaining hardware confirmation
are recorded in `build/codex/fx-gllost-report.md`.
The full `nice -n 19 python3 -B tests/host/test_render3d.py` run passed all
34 tests (4592.733 s), including qualification faults, idle/event containment,
resource ownership and the new interruption tests. The focused ASan/UBSan
run passed its assertions, then LeakSanitizer failed to initialize its ptrace
inspection in the sandbox. Leak detection was left enabled; that run is not
claimed as a sanitizer pass.
The desktop v3 suite (`nice -n 19 python3 -B -m unittest
tests.host.desktop.test_v3`) passed all four tests (139.340 s), including the
callback-before-heartbeat, animation, live-clock, failed-repaint and unchanged
watchdog deadline regressions. Existing frame goldens were unchanged.
The native GL instrumented replay also completed its C assertions at 640x480
and 1024x768, including four interrupted read/guard frames. Each 1.5 ms
interruption caused zero provider retries; each 250 ms interruption caused
one resumable retry. It then hit the same LSan ptrace restriction at exit.
The existing helper's optimized mode (`_native_hardware_replay(sanitize=False)`)
completed successfully, including all six scene records, the interruption
tests, refusal/revoke/close handling and framebuffer comparisons. This is a
complementary functional result, not a completed sanitizer leak check.
The optimized Graphics Demo benchmark produced 18 records at 320x240 and
640x480 (six steady frames each). At 640x480 the host frame helper measured
4.905/5.251/1.864 ms for Automatic flat cube/Gouraud cube/tiles and
445.126/445.897/228.361 ms for explicit Hardware. Hardware read both
attachments every frame, with no steady uploads; Automatic and Software
made no provider exchanges. These wall times include the CPU mock Savage
and are not a physical GPU prediction; the complete table is in the report.

Removing false losses does not remove the cost of forced hardware rendering
to a RAM-composited window. Each 640x480 frame downloads colour and D16,
614,400 pixel accesses plus 4,096 guard accesses. At the existing host
model's deliberate 2 us/read fault-injection cost, the readback alone costs
1,236,992 us, using four calls per attachment (six resumable retries total).
The earlier T23 estimate of 0.75 us/access in
[`fx-q3-savage.md`](fx-q3-savage.md) gives about 464 ms before rendering,
conversion, scheduling and desktop composition. Those are model estimates,
not measurements of this patch on hardware. Fullscreen GPU presentation
keeps its existing path without those attachment downloads.
