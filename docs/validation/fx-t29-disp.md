# fx-t29 `disp`: mode changes with a failed accelerator, DOS window present cost

Directive `docs/directives/fx-t29.md`, item 2. Host work only; the QEMU and
hardware records the lead must check are listed at the end.

## Evidence (img29 hardware log de346273, read in place)

- Lines 459–466: the SuperSavage engine is quarantined after a 3D deadline,
  both resets fail and the lockup is confirmed with `cpu=software`
  (the hung job was proven offscreen). 2D acceleration is off for the boot.
- Lines 680–684: the first DOS full-screen request stops the accelerator; the
  3D owner refuses (`device-lost`), fbdev records `revoke_failed
  step=accel-stop ... continuation=abandon` and quarantines the driver.
- Line 686: `[registry] conflict: supersavage-mode wants 3:c0100000-c0180000
  held by savage2d reason=overlap`. Line 687: `native_supersavage
  phase=claim result=-22 stage=claims ... refusal=none`. Lines 688–698: the
  desktop is restored and the request becomes windowed
  (`fullscreen=0 continuation=windowed error=-22`, `[dosvm] fullscreen_refused`).
  The same sequence repeats for every later request (748–766, 774–792,
  1042–1062, 1090–1108, 1110–…).
- Lines 11267 and 11526, same boot, after the lockup: the Quake III lease
  sets 112h and returns to 118h through the video BIOS
  (`mode_path ... path=firmware-vbe result=0` both times).
- img25 (0855c176) and img26 (22238e8a): every DOS full screen on this panel
  went native claim → `native_supersavage state result=-95 ... refusal=active-lcd`
  → `fullscreen=1 mode=19 desktop_mode=280 provider=firmware-video`.

## Root cause

The abandoned accelerator keeps its register-BAR lease (`savage2d`,
MMIO BAR0, 512 KiB) quarantined. `savage2d.c` offers a takeover to
`supersavage-mode` only with an idle proof (`register_idle`), which a
confirmed lockup cannot give, so the lease stays unoffered (design rule
f3-43: "unsafe MMIO and unoffered quarantines still conflict").
`supersavage_display_begin` then failed its second claim with the
registry's overlap error (-EINVAL) and returned it. `display_fullscreen_begin`
and `display_set_for_present` fall back to the video BIOS only on
-EOPNOTSUPP, so the request was refused before the provider could even read
the panel routing that has always sent this machine to the firmware path.

The defect class: a native mode provider treated "another owner holds a
resource only the native path uses" as a refusal of the mode change, instead
of "the native path is unavailable, use the standard VGA/VESA path".

## Sources

- Microsoft Windows 98 Resource Kit, chapter 24 (Display): "If a display
  driver fails to load or initialize when Windows 98 is started, Windows 98
  automatically uses the generic VGA display driver"; Safe Mode uses the
  standard VGA driver. Chapter 26 (Graphics compatibility options): the
  hardware-acceleration slider down to None (`SafeMode=2`) leaves the
  display usable through the DIB engine. Acceleration failure never removes
  mode setting.
- VESA BIOS Extension Core Functions 3.0 (1998-09-16), functions 4F02h,
  4F04h (save/restore state) and 4F01h:
  <https://www.cs.utexas.edu/~dahlin/Classes/UGOS/reading/vbe3.pdf>. The
  firmware full-screen transaction (`biosvm_video_fullscreen_begin`) uses
  only these, plus the VGA ports and the A000h aperture; it never claims the
  register BAR (`biosvm.c` `claim_video`).
- X.Org xf86-video-savage 2.3.9, `src/savage_driver.c`
  (<https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/xf86-video-savage-2.3.9/src/savage_driver.c>;
  read from the local source tarball in `build/downloads/f7-sources/`):
  `SavageLeaveVT` always calls `SavageWriteMode`; `SavageWriteMode` resets
  the engine with `SavageGEReset` when CR66 bit 0 is set and programs the
  mode regardless; `SavageGEReset` retries the CR66 bit 1 reset and only
  logs "restarting S3 graphics engine reset" on failure. A locked engine
  never blocks the VT/mode switch.
- In-tree `docs/design/supersavage-fullscreen.md` (fx-biosvm amendment 1:
  firmware owns unqualified panels; f3-43: offered takeovers only).

## Decisions

1. **Firmware selection, not refusal.** When the provider's claim of the
   mode MMIO window (inside the register BAR) meets an overlapping owner,
   `supersavage_display_begin` returns -EOPNOTSUPP with
   `refusal=accelerator-lease`, before any port or MMIO access, releasing
   the claims it took. Both display clients already route -EOPNOTSUPP to the
   video BIOS (`fullscreen=1 ... provider=firmware-video`; leases
   `path=native-refused-firmware-vbe`). The accelerator's quarantined lease
   is never released, reused or reset.
2. **Conflicts the firmware shares stay refusals.** A conflict on the VGA
   colour/mono ports or the A000h aperture names an owner the BIOS path
   needs as well; a transient claim failure (-EBUSY, -ENOMEM) is retried.
   Both still refuse, as before.
3. **No native takeover of a locked engine.** The native mode path could
   program the CRTC without engine commands (`supersavage_mode.c`), but a
   takeover would need a new idle proof for an engine that failed two resets.
   The firmware path is the Windows 98 behaviour, is what this panel uses
   anyway (active LCD), and is proven on this exact boot after the lockup
   (lines 11267, 11526). `savage2d.c` and the 3D paths are unchanged.
4. **Stale diagnostics.** The claim record now starts from cleared
   stage/register/refusal fields, so a claim refusal cannot repeat the
   previous session's `active-lcd` diagnosis.
5. **Scanout and cursor on return.** Unchanged and already covered:
   `display_fullscreen_end` restores the desktop mode through the same BIOS
   transaction (4F04 restore, then the verified framebuffer commit); the
   savage hardware cursor was hidden at quarantine (CR45 bit 0) and the
   desktop keeps the software pointer (`pointer=sw`). `fbdev_change_end`
   asks the driver for recovery and records the refusal (`reason=lockup`).

## Audit: display clients whose mode change depends on accelerator state

| Client | Path | Before | After |
| --- | --- | --- | --- |
| DOS full screen | `display_fullscreen_begin` → provider `begin` | claim conflict → windowed | firmware video |
| Win32 present lease (DirectDraw exclusive, OpenGL/3D full screen) at a packed mode the provider supports | `display_set_for_present` → provider `begin` | claim conflict → lease refused | `native-refused-firmware-vbe` |
| Win32 lease at a mode the provider does not support (112h, 118h) | firmware VBE | works (img29 11267/11526) | unchanged |
| Display Properties, H-page check mode, DPMS, power suspend | firmware VBE only (provider used only for delegated leases) | works | unchanged |
| Any mode change while the accelerator is busy (EBUSY/EAGAIN/EINTR) | `fbdev_change_begin` | refused, retried | unchanged (transient) |
| Any mode change after a lockup whose hung job may reach visible pixels (`lockup cpu=blocked`) | `fbdev_change_begin` `refused-unsafe` | refused | unchanged: fx-t26 review P1 leaves this to a lead decision (open, see the report) |

The SuperSavage provider is the only native mode provider in the tree
(`display_driver_mode_bind`, `s3savage_register.c`), so the class has no
other instance.

## The windowed DOS lag

Line 1041 (2 s window, accelerator off): 47 frames, 106 presents,
3,080,856 LFB bytes, `present_us=290000`, `composite_us=23000`,
`direct_px=406400`. The DOS window is presented straight from its 320-pixel
surface (fx-doswin3 direct path) by `grant_present`, which took one presenter
hold, one present_begin/present_end with a write-combining drain, one
`display_driver_record` and one preemption point per 1280-byte row: about
200 per frame for a full 320x200 frame. The same boot's VM records for
generation 8578, windows 5–6, show where the rest of the window's time goes:
guest 13 % of the CPU, monitor 37–48 % (160,120–186,928 GP exits per 5 s),
165,805 VGA port remaps costing 341 ms per 5 s, presenter dispatch delay up
to 60–84 ms. That is the windowed planar-VGA emulation, which full screen
removes: the img25/img26 games ran these phases full screen.

Change: `grant_present` stages consecutive rows narrower than the 4 KiB
staging page together (`band = 1024 / width` rows; 3 for a 320-pixel window,
1 for rows of 1024 pixels or more), so one presenter hold carries up to the
4 KiB that one full-width row already carried. Per 320x200 frame: 67 holds,
drains and preemption points instead of 200. Hold length in bytes and the
generation/grant checks between holds are unchanged.

Not changed: the scheduler and the VM monitor. Their share needs a hardware
trace with the full-screen fix in place (see the report).

## Host regressions

- `tests/host/supersavage_display_test.c` `img29_quarantined_accelerator`:
  the recorded lease (`savage2d`, BAR0, quarantined, unoffered) and five
  requests (13h three times, 101h, 111h): -EOPNOTSUPP, record
  `phase=claim result=-95 stage=claims ... refusal=accelerator-lease`, no
  port/MMIO access, all provider claims released, accelerator lease
  untouched, no strike. A quarantined VGA-port lease and a transient claim
  failure still refuse. Fails on the old code (returns -EINVAL). The fixture
  registry now answers overlaps with -EINVAL, as `registry.c` does.
- `tests/host/proc/desktop_test.c`: a 320x200 surface presented at
  352,284 on 1024x768x32: 67 preemption points (200 before; fails on the old
  code), exact pixels everywhere, a bottom-clipped narrow band, and a
  generation change between bands stopping after the first band.
- Display-service routing of -EOPNOTSUPP after an abandoned stop is the
  existing `display_test.c` fx-accellost T23 sequence.
