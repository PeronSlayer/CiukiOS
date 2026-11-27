# fx-3dquar: every 3D backend charges its 2D engine only for an uncontained 3D failure

Directive: [fx-3dquar](../directives/fx-3dquar.md). Previous step:
[fx-savage3d2](fx-savage3d2.md), whose audit ("A failed 3D probe no longer
quarantines the 2D engine") found that ten other families still charged
their 2D engine for every 3D failure. This record covers those ten, the
shared rule now in the render3d core, and the decisions taken.

## The defect class

A render3d backend's `quarantine` hook is called for any 3D failure: by
the backend itself, by its qualification code and by the generic render3d
service (`render3d_device_lost`). In all ten families the hook went
straight to the 2D owner's fault path, so a refused qualification of a
restored, idle engine (a wrong pixel, a spent budget, an unreadable copy)
turned 2D acceleration off and retained the durable marker, which also
blocks 2D acceleration on later boots (DM8/f7-13 policy, fx-accellost).
Four related instances belonged to the same class:

- owners wrote the 2D flags directly when a claim release failed, even
  with a proven-idle engine (radeon, matrox, mach64, sis, tdfx, unichrome);
- owners returned `-EIO` from their mode-change stop for any lost 3D
  device, so the 2D driver quarantined itself at the next mode change
  (radeon, matrox, sis, tdfx, unichrome, vmwaresvga; mach64 and Savage
  already followed the fx-accellost rule);
- matrox's fullsize probe ran its D-F2 2D packet on a mode-size scratch
  after `fullsize_testing` was cleared, so every refused fullsize gate
  failed the packet's extent check and charged the 2D engine;
- mach64 stored a coverage-mismatch pixel index in `guard_offset`, which
  the new rule would have read as a guard overrun.

## The shared rule (render3d core)

`render3d.h` now holds the fx-savage3d2 rule as three inline helpers, used
by Savage and by the ten backends:

- `render3d_contained(dirty, guard_overrun, engine_idle)`: a failure is
  contained when the job left no shared register changed (`dirty` = 0),
  no guard was overwritten and the 2D engine is proven idle;
- `render3d_fault_decide(contained, qualifying)`: contained during
  qualification is `R3D_FAULT_REFUSED` (3D off for this boot, 2D, claims
  and scratch kept, marker cleared), contained at run time is
  `R3D_FAULT_LOST` (3D lost, 2D keeps running), anything else is
  `R3D_FAULT_CHARGED` (the 2D engine goes through its own fault path, the
  marker is retained);
- `render3d_probe_result(error, lost, refused, blocked)`: the owner's
  result word.

`render3d_probe_worker.h` adds `bg_charge_unproved`, used by the owners
after a failed claim release: the claims stay quarantined in the registry
and the 2D flags change only when the engine has no idle proof (the
presenter is not held there, so no cursor or engine register is touched).

Savage now calls the same helpers; its behaviour and the fx-savage3d2
tests are unchanged (`test_render3d.py`, see the report).

A failed 2D self-check after a probe (matrox D-F2 packet, mach64
`check_2d`, intel `selfcheck2d`, i810 `check2d`, virge `check_2d`, tdfx
`check_2d`, unichrome `uc3d_selfcheck`, vmwaresvga owner `self_test`) is a
2D failure and is never contained: those callers pass `charge=true` (or
leave the job uncontained) whatever the 3D state.

Every family records the result in the same form as Savage:

```
... result=qualified|refused|failed|blocked ... marker=clear|retained contained=0|1 accel2d=0|1
```

`contained` is the decision of the last 3D failure, `accel2d` whether the
2D engine is still active and not quarantined (virge has no 2D owner yet:
there `accel2d=1` means the probe did not charge it). i810 and tdfx keep
their existing word `refused` for every non-lost refusal; unichrome keeps
`quarantined` for a charged failure.

## Restore accounting per backend

No register programming was added or changed. Each backend's `dirty` mask
covers exactly the state its existing, documented job sequence changes,
and is cleared only where that sequence already verified the restore.

| Backend | Dirty from | Cleared when | Idle proof | Uncontained also when |
| --- | --- | --- | --- | --- |
| radeon (R100/R200) | phase 3 (first 2D GMC / 3D state write) | `idle3d` (2D proof, RB3D DC/ZC flush) then `restore_state` read back every saved 3D register (documented masks) and DST/SRC_PITCH_OFFSET | engine `active`, not quarantined, `cpu_safe` | `save_state` read all ones (no proof) |
| matrox (G200/G400) | phase 3 | `restore_state` rewrote the 2D owner's init set and the documented 3D reset values, then `sync` proved idle (write-only registers: no readback exists) | same | D-F2 2D packet failed or could not run |
| mach64 (Rage Pro) | first engine write (`render3d_writes` moved) | idle proof then `restore_state` verified the saved set | same | `save_state` saw FIFO error, busy GUI or dead MMIO; `check_2d` failed |
| sis (300) | SR1E module write | fresh all-engine idle, every saved 3D/2D register read back, SR1E read back | same | first idle wait failed or SR1E unreadable |
| intel (830M/865G) | first packet submit | baseline (or saved state) resubmitted and the idle proof passed | last idle proof passed and the 2D lease is live (`intel2d_3d_live`) | idle proof or `selfcheck2d` failed, lease revoked |
| i810 | `begin` (low ring, fences, status page, high-ring enable borrowed) | `finish` verified every register, the guards and `video_sync` | `finish` succeeded or the 2D pixel check passed | `check2d` failed |
| virge (ViRGE/DX) | first 3D register write | saved values rewritten and read back equal on an idle engine | `wait_for` idle passed | command or saved register unreadable, no idle; a fault during drawing is never blindly restored (existing rule), so it stays dirty |
| tdfx (Voodoo3/4/5) | first register write | baseline shadow replayed, fence idle, guards and textures verified, `check_2d` passed | that restore (or the initial fence) succeeded | restore or 2D check failed |
| unichrome | first engine write of the job | HC baseline redispatched, `uc3d_selfcheck` passed, idle (D-F2 chain) | engine `active`, not quarantined, `cpu_safe` | every internal caller (guard, 2D bank restore, self-check, no idle, HC restore) is uncontained by construction |
| vmwaresvga (SVGA3D) | a submitted FIFO batch | the batch passed its fence (each batch defines and destroys its own surfaces) | engine `active`, not quarantined, `cpu_safe` | owner self-test failed or the host context was not destroyed |

Where a backend has no restore path the failure stays uncontained, as the
directive requires: virge after a fault during drawing (its databook gives
no safe restore of an executing engine), i810/tdfx/intel/virge when the
idle proof or 2D check failed, and every backend whose state read all ones
before the first write (the shared engine then has no idle proof).

## Decisions

1. **Numeric refusals record `refused`.** matrox, mach64, sis, virge,
   tdfx, i810, intel and vmwaresvga already refused a restored pixel or
   coverage mismatch without charging 2D, but logged `blocked` (or nothing
   distinct). Their probes now pass that mismatch through the same
   decision, so it logs `result=refused ... contained=1 accel2d=1`.
   Precision-only mismatches that reduce capabilities (radeon, matrox,
   mach64, sis and vmwaresvga Q3) are unchanged: they never refuse the
   device.
2. **Unreadable state is not contained.** An all-ones read before any
   write (radeon `save_state`, mach64 `save_state`, sis SR1E, virge
   command register) gives no idle proof of the shared engine, so it
   still charges the 2D engine (existing tests radeon owner variant 7,
   matrox variant 7, mach64 fault 1, sis variant 7 keep their result).
   This differs from Savage's MM485xx case only because those families
   read 2D and 3D state through the same failing window.
3. **Contained run-time loss never blocks the 2D stop** (fx-accellost
   rule, already applied to Savage and mach64): radeon, matrox, sis, tdfx,
   unichrome and vmwaresvga owners return 0 from their stop when the lost
   device was contained and the 2D engine is idle; the claims stay
   quarantined in the registry.
4. **Owner release failures** charge the 2D engine only without an idle
   proof (`bg_charge_unproved`); the claims stay quarantined either way.
5. **matrox fullsize D-F2 packet** keeps `fullsize_testing` while it runs,
   so the mode-size scratch stays admissible and a refused fullsize gate
   no longer fails the packet.
6. **mach64 guard flag**: `guard_overrun` is set only by a guard word
   mismatch; `guard_offset` keeps its existing double use for evidence.

## Host evidence

Each family's suite has a contained and an uncontained case at the owner
(marker) level and at the backend level; the cases fail on the old code
because the old `quarantine` hooks always charged the 2D engine and the
new fields did not exist.

| Family | Contained: 2D kept, marker cleared | Uncontained: 2D charged, marker kept |
| --- | --- | --- |
| radeon | backend faults 1, 3, 7 (dropped draw, copy corruption, slow readback): `refused`, MM state restored; owner variant 10 (readable idle register file, wrong pixels) | backend faults 2, 4, 5, 6, 8; owner variant 7 (all-ones state) |
| matrox | numeric refusal (`minimum` dropped draw); run-time loss before any drawing register; owner variant 10 | backend faults 0-4 (guard included); owner variant 7 (dead MMIO) |
| mach64 | faults 5, 9 (coverage/numeric); run-time loss of a restored engine; owner variant 16 | faults 1-4, 6-8, 10-13; run-time loss without idle proof; owner variants 17, 19 |
| sis | fault 0 (dropped draw); owner variant 13 | faults 1-5; owner variant 7 |
| intel | run-time write/read/submit/watchdog faults (lost, owner not charged); probe faults 3, 6 (`refused`); owner variants 5, 6 | restore, idle, guard, lease faults; probe faults 2, 4, 5; owner variants 4, 7 |
| i810 | runtime kinds 0 (refused `begin`) and 4 (new: restored, idle, wrong pixels); owner seam `CIUKI_I810_FAULT=contained` | kinds 1-3 (restore, guard, hang); owner seam `charged` |
| virge | probe variants 6 (budget) and 13 (new: wrong pixels); run-time loss of an idle engine | probe variants 5, 7, 8, 9; execute faults |
| tdfx | experiment failure after a verified restore (reverse clock), readback without re-entry, CPU copy mismatch; owner scenarios `h3-pixels`, `h5-pixels` (new) | experiment faults 0-5, ownership lost before restore; owner `h5-fault` |
| unichrome | budget refusal (owner fault 6, now with `contained=1 accel2d=1`); run-time loss of a restored, idle device | probe faults 0-1, 4-7; owner fault 7 (guard) |
| vmwaresvga | fault 3 (dropped draws); owner variants 13, 15 | faults 0-2, 4; owner variants 7, 18, 19 |

## References

- fx-savage3d2 and fx-accellost records: [fx-savage3d2](fx-savage3d2.md),
  [fx-accellost](fx-accellost.md).
- Family design contracts and their sources, unchanged by this directive:
  [radeon](../design/f7-family-ati-radeon.md) (X.Org xf86-video-ati 6.14.6,
  [Linux v6.1 radeon_reg.h](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/radeon/radeon_reg.h)),
  [matrox](../design/f7-family-matrox-g.md) (Matrox
  [G400 specification](https://old.vgamuseum.info/images/stories/doc/matrox/mga-g400_spec.pdf),
  X.Org xf86-video-mga 2.0.0),
  [mach64](../design/f7-family-ati-mach64.md)
  ([X.Org xf86-video-mach64 6.9.6](https://www.x.org/releases/individual/driver/xf86-video-mach64-6.9.6.tar.bz2)),
  [sis](../design/f7-family-sis-300.md)
  ([xf86-video-sis sis300_accel.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis300_accel.c)),
  [intel 830](../design/f7-family-intel-i830.md)
  ([Linux v6.1 gen2_engine_cs.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i915/gt/gen2_engine_cs.c)),
  [i810](../design/f7-family-intel-i810.md)
  ([Linux v6.1 drivers/gpu/drm/i810](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/i810)),
  [virge](../design/f7-family-s3-virge.md)
  ([S3 ViRGE databook](https://vgamuseum.info/images/doc/s3/virge.pdf)),
  [tdfx](../design/f7-family-3dfx-voodoo.md)
  ([Glide 3 h3 sources](https://github.com/sezero/glide/tree/2f226f0f9225ce8ee83e6a4a7042981e719d19ee)),
  [unichrome](../design/f7-family-via-unichrome.md)
  ([openchrome via_3d.c](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_3d.c)),
  [vmwaresvga](../design/f7-family-vmware-svga3d.md)
  ([Mesa 21.3.9 svga3d_cmd.h](https://gitlab.freedesktop.org/mesa/mesa/-/raw/mesa-21.3.9/src/gallium/drivers/svga/include/svga3d_cmd.h)).
- Restore sequences, idle proofs and guard checks are the ones already in
  each backend, cited in those contracts; this directive only accounts for
  them and changes who is charged.
