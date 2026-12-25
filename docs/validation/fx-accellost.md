# Lost acceleration after a refused accelerator stop (fx-accellost)

Research checked 2026-10-30 19:50–20:20 CET, before implementation. Host
evidence only; it does not qualify the SuperSavage IX/C laptop. The directive
is fx-accellost (`docs/directives/fx-accellost.md`, in git history); the evidence is the owner's
private serial capture of hardware image `74f361b1` (read in place, not
copied; line numbers below refer to it).

## What the capture and the code establish

**One cause, four latches.** The runtime 3D probe (capture lines 1347–1358)
ends `result=failed reason=engine_probe error=-5 phase=1 packets=0`. In
`savage3d_owner.c` the word `failed` is printed only when `device.lost` is
set, and `phase=1` with `expected=actual=0` and no guard offset can only come
from `save_state()` in `savage3d.c`: one of its MMIO reads (the 17 pipeline
registers MM48584–MM485EC, MM48C40 or MM850C) returned `0xffffffff` before any
3D write. The probe then called the backend `quarantine()`, which

1. set the 2D engine's `quarantined`/`!active` flags itself, so `caps` became 0;
2. never cleared the hardware cursor enable (CR45 bit 0), unlike every 2D
   quarantine path (`fault()`, `savage2d_quarantine()`, `stop_engine()`):
   the frozen cursor copy the owner saw while the software pointer moved;
3. made fbdev latch `accel_blocked` at its next unlock (the bound driver's
   snapshot reports the quarantine), so `fbdev_accel_schedule()` refused every
   later activation, including after a mode change;
4. left `device.lost` and a retained, quarantined scratch service, so
   `savage3d_owner_stop()` refused every later 2D stop (`render3d_close()`
   returns EIO for a quarantined service; the `device.lost` check follows).
   That is the EIO of all three Warcraft II revokes (lines ~1616 onwards):
   fx-war2fs's idle-before-owner ordering does not change it.

Savage `eligibility()` also refuses `engine.quarantined` forever. No path ever
cleared any of these latches, hence 125 later records with
`caps=0 vram_rows=0 pointer=sw`.

The owner's disk log of the same session (`disk/boot.txt`, private, read in
place) continues for about three more hours. After the probe failure (its line
892) and the refused Warcraft II revokes (lines 1022–1066), every later mode
set failed at the same step. Quake III Demo's leases, for example, got
`mode_failure mode=274 stage=framebuffer-begin error=-5 path=firmware-vbe`
and three times `mode=273 ... path=native-driver`, each followed by
`present_lease=grant ... result=-5` (lines 19277–19356). `framebuffer-begin`
is `fbdev_change_begin()`, i.e. the same refused accelerator stop: one
unprovable stop blocked every full screen for the rest of the session.

**Shell-stage "stalls".** Of 5,225 desktop stall records, 5,186 are
`stage=shell wait=shell` and 39 `wait=mixer-poll`, all with
`input_pending=0 work_pending=0` and `no_frame_ms` mostly 500–560. The
watchdog compares the time with `loop_ms`, which `desktop.c` stamped only
before the idle sleep. An idle turn sleeps up to one second (the clock
deadline), so at the next turn's first blocking call the stamp is already
older than the 500 ms limit, whatever that call costs; the
IDLE-to-SHELL transition wakes the observer exactly then. The calls between
`desktop_stage(STALL_SHELL)` and `mixer-result` are `lowres_service()`
(media mailbox lock, call 76 resource snapshot under `irq_save`, process
list) and, once a second, `ciuki_power_status/events/QUERY` (cached
snapshots in `power_source.c`/`power.c`, no APM/ACPI/EC call) and
`ciuki_power_policy` (queued). None reaches firmware or the EC, so none
moves to a worker; the measurement was wrong. The 39 `mixer-poll` records
are the same artefact, in `desk_w32_poll()`, which ran under that label.

**Software path cost (capture figures, 1024x768x32).** Desktop records with
the engine (2 windows) and without it (160 windows) both upload to the LFB at
about 30 MB/s (31.0 and 29.8 MB/s while presenting) and compose about
8.5 pixels/µs. A full-screen software frame is therefore about
3.1 MB / 30 MB/s ≈ 105 ms present plus 786,432 px / 8.5 ≈ 92 ms compose,
about 200 ms; the heaviest software window (line 2642) spent 731 ms of 2 s
in composition and presentation for 20 frames. The engine saves window moves
and scrolls (screen copies) and the pointer save-under; a dialog button's
damage (about 75x23 pixels) costs well under 1 ms either way. The Quake III
Demo setup's slow buttons are not explained by it: while its dialog was open
the setup process averaged 456 ms kernel and 146 ms user time per second,
its Win32 `IPCReceive` waits were quantised at about 255/510 ms, and the
desktop recorded it `not-responding cause=busy`. That is a Win32 server
path, outside this directive.

## Sources and decisions

- X.Org savage driver
  ([`savage_cursor.c`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_cursor.c),
  `SavageHideCursor`/`SavageShowCursor`): the hardware cursor is enabled and
  hidden by CR45 bit 0 (`inCRReg(0x45) & 0xfe`), the bit `savage2d.c` already
  uses. **Decision:** the 3D quarantine hides it with that same write; no new
  register.
- X.Org [`savage_dri.c`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_dri.c)
  `SAVAGEDRISetupTiledSurfaceRegs` and
  [`savage_accel.c`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_accel.c)
  `SavageSetGBD_PM` (the SuperSavage path): MM850C is read-modify-written;
  MM48C40 (`TILED_SURFACE_REGISTER_0`) is only written.
- Linux DRM savage v6.1
  ([`savage_state.c`](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/savage/savage_state.c)
  `savage_verify_state_s4`/`savage_dispatch_state`,
  [`savage_bci.c`](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/savage/savage_bci.c),
  [`savage_drv.h`](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/savage/savage_drv.h)):
  SuperSavage is not in `S3_SAVAGE3D_SERIES`, so it takes the Savage4 state
  path; 3D state (selectors 0x1e–0x39) is only emitted with
  `BCI_SET_REGISTERS`; the only MMIO reads are the status/event words
  (MM48C00/48C60/48C64).
- Mesa 7.7 savage DRI
  ([`savagestate.c`](https://chromium.googlesource.com/chromium/deps/mesa/+/3a0db227ffe90888ad760c61a63226988c974e00/src/mesa/drivers/dri/savage/savagestate.c)
  `savageEmitOldState`/`savageEmitChangedState`): the driver keeps software
  shadows (`regs`, `oldRegs`) and re-emits them; it never reads 3D state back.
- S3 [Savage4 Registers RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf)
  §10 is the only source for the MM48584+ read addresses, and it describes the
  Savage4. No source documents read access to that block on SuperSavage.

**Decision (3b).** The probe's `minimum` phase differs from every upstream
driver only in reading the 3D state back before the first write; command
packets, idle mask (`0x00e1ffff/0x00e00000`, X.Org `WaitIdleEmpty4`) and
event tags already match. No source supports another read path or a register
change, so none is made. An all-ones read there now returns `-ENXIO`, a
refusal before the first write, which quarantines nothing. This is the
policy the Mach64 owner already applies (`mach64_3d.c`, "a refusal before the
first write ... is not [quarantined]"). The result record names the register
and the value (`reason=state_unreadable phase=1 expected=<MMIO address>
actual=ffffffff`) for the next trial. The marker clears, because nothing was
written; the deterministic refusal is not repeated for later modes of the same
boot.

**Decision (3a).** Each probe job already takes the shared lease
(`fbdev_render3d_prepare` pin, then `fbdev_render3d_enter`: presenter, the
drawing claim, `accel_inflight` and a 2D sync), borrows only the revocable
offscreen cache, saves and verifies the 2D descriptors it touches and
returns the cache afterwards. What broke the later 2D stop was the loss latch.
The owner now accepts the 2D stop of a lost device, or of a quarantined
engine, once 2D idle is proven. It keeps the 3D claims quarantined and the
lost service retained (record `[3d] stop state=lost-retained`). Without the
idle proof it still refuses.

**Decision (unprovable stop).** A stop that cannot prove idle no longer
blocks mode changes forever, at two levels. (1) The Savage stop resets the
engine before giving up: X.Org
[`SavagePreInit`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
pulses CR66 bit 1 for 10 ms each way to "reset graphics engine to avoid
memory corruption", the same `reset_engine()` the activation already uses.
The reset is bounded (two 10 ms delays and one 20 ms idle observation) and
retires a stale event tag; the VGA ports are claimed again for it if a fault
released them. It is recorded as `[accel] savage stop_reset`. It applies only
to an engine whose activation completed: an activation that never proved idle
keeps its cached rejecting guard (the existing `savage2d_test` rule). (2) If the
stop still fails, `fbdev_change_begin()` distinguishes three cases. A busy
owner (EBUSY/EAGAIN/EINTR) refuses that one change (`continuation=refused`).
A writer that is still unproven after the reset keeps the existing rejecting
guard (`continuation=refused-unsafe`, the `display_driver_test` lifecycle
rule: no CPU or firmware pixels beside an unproven writer). Any other failure
of a CPU-safe accelerator, which is the T23 case (idle proven, only the
lost-device owner refused), abandons the accelerator for the boot
(`continuation=abandon`). fbdev then calls the driver's quarantine hook, which
hides the cursor and gives up the leases it can, so the firmware path can
claim the VGA ports, and the mode set proceeds. This supersedes fx-war2fs's
"an EIO stop keeps the accelerator and returns windowed" for that case; the
errno is still recorded.

**Decision (3c).** A budget overrun before the marker or any packet is
contention, not a hardware result. The T23 boot probe spent 500 ms in the
VRAM preflight. Such an attempt is recorded as `result=deferred` and the
background worker retries it once, 10 s later, for the same mode. That is
past the start-up burst and inside the self-test's 60 s 3D check. Overruns
after the marker keep the retained-marker policy.

**Decision (pointer).** The 3D quarantine goes through `savage2d.c`. With the
presenter held it is `fault()`: cursor hidden, 2D registers left as the probe
found them (the existing backend invariant: a faulted probe leaves the GBD
unchanged and writes nothing outside BCI but AGD/tile), leases released.
Without the presenter no CRTC index/data pair may race the
desktop's cursor writes, so, like the Mach64 owner, the engine closes now and
the hide and release are owed. A new optional `accel_ops.cursor_off` takes
them under the presenter. fbdev calls it for the desktop's hide request
(CURSOR_SHOW 0) and for lease/grant hides (`fbdev_cursor_hide`), and the stop
takes them as well. The desktop no longer assumes the kernel hid the cursor:
the end-of-frame engine-loss check, the failed screen copy and a
same-generation reset ask before drawing the software pointer.

**Decision (recovery).** The owner's Windows 98 Resource Kit (read in place,
`build/rskt/` of the main checkout) describes the model the directive states.
Chapter 24, "Display Driver Overview" (`wrkc24_3.htm`): minidrivers use the
DIB engine for operations "that do not pass to the adapter for hardware
acceleration", and the generic driver replaces a display driver only when it
"fails to load or initialize". Chapter 26, hardware acceleration settings
(`wrkc26_5.htm`): a software cursor (`SwCursor=1`) or DIB-only drawing
(`SafeMode=2`) is a user-selected troubleshooting setting, never an automatic
consequence of one failure. New hooks `display_driver.recoverable/recover`:
Savage allows only
a quarantine imposed by the 3D owner (never a 2D drawing or idle fault),
twice per boot. fbdev's snapshot latch is now marked separately, so only it
can be cleared, and every other block stays permanent. Recovery stops the
engine through the driver's own stop (idle proof required) and re-runs the
unchanged production sequence: marker BEGIN, `savage2d_init` with CR66 reset,
BCI self-test, marker CLEAR. A quarantined stop restores no register, so that
activation reads the driver's own CR31/CR50/CR55/GBD/BCI programming; the
values saved at the last firmware activation are carried over instead, and
the next real stop still restores what firmware set before its mode set. Each attempt is recorded
(`[accel] recover trigger=... result=scheduled|refused reason=...`); a failed
initialisation keeps the existing recorded quarantine. Triggers: the first
display call after the fault (`render3d_fault`), the window resuming after a
refused (busy) full-screen revoke (`refused_stop`), and `fbdev_change_end`
(`mode_change`). Before the new activation, a 3D fault's pending quarantine
record is emitted, so it never follows the new summary.

**Decision (watchdog).** The turn stamps its own start (`desktop_turn_begin`)
before leaving the idle stage. Every call before `mixer-result` carries a
label: `lowres`, `lowres-disk`, `lowres-media`, `lowres-memory`,
`lowres-processes`, `lowres-present`, `power-status`, `power-update`,
`power-events`, `power-query`, `power-apply`, `power-policy`; `w32-poll`
precedes `desk_w32_poll`. A real block of more than 500 ms is still reported
and now names its call.

## Not established by this evidence

- Which of the 19 reads returned all-ones, and whether SuperSavage decodes the
  MM48584+ block for reads at all. The next trial's result record names the
  register.
- The `irqoff_section=registry_valid irqoff_max_us=4219` record is unrelated
  to the 500 ms records and is left as an observation.
