# Functional display admission (fx-3dgate)

Research checked on 2026-11-16 before implementation.

The owner's rule is functional admission with containment of real device faults.
Raster comparisons and durable attempt bookkeeping are diagnostics, not evidence
of an engine hang. This supersedes the cached minimum recheck on ordinary Savage
mode/lease transitions and any default pixel oracle admission described earlier.

Primary sources checked:

- [Linux Savage BCI source](https://kernel.googlesource.com/pub/scm/linux/kernel/git/gregkh/driver-core/+/7cfde0af731c14664e3882c7ba77ace1059f2c5e/drivers/gpu/drm/savage/savage_bci.c),
  `savage_bci_wait_event_*`, FIFO waits: completion is established by bounded
  status/event observation. The BIOS resets the event tag on a mode change;
  a mode transition is not, by itself, a failed device.
- [X.Org Savage driver](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c),
  `SavageWriteMode`, `SavageGEReset`: mode entry restores engine configuration;
  timeout recovery resets the GE and checks idle/FIFO status.
- [X.Org Savage acceleration](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_accel.c),
  `SavageInitialize2DEngine`, `SavageSetGBD_PM`: the existing owner initializes
  BCI and descriptors. It does not establish admission by matching a software
  renderer's pixels.
- Microsoft Windows 98 Resource Kit, chapter 26, “Setting Graphics
  Compatibility Options”, local read-only `build/rskt/wrkc26_5.htm` in the lead
  checkout: full acceleration is the default; selective fallback responds to
  observed compatibility failures. This is the Windows 98 model, not WDDM TDR.

Repository/log analysis:

- The boot minimum completed and qualified the engine. On the later 640x480
  generation the same layout key set `revalidation_pending`. The next
  `savage3d_owner_prepare` called `qualification()` on the client path.
- The second minimum passed: engine time 794 us, final status `07e00000` and
  restored power `00003f00`. Its 3,413,416 us interval includes 3,359,885 us
  yielded to other work. The 2,595,792 us read interval also includes scheduler
  time, so these counters must not be added or attributed entirely to UC reads.
  The owner does use volatile MMIO aliases, but this excerpt cannot measure
  their independent bus latency.
- CLEAR then took 1,558,097 us and returned `-VFS_ETIMEOUT` (-205), a storage
  deadline failure. It overwrote a successful engine result with
  `reason=marker_clear hardware=0`. No GPU fault is shown by this excerpt.
- Ordinary stop clears generation admission but preserves the layout key.
  Therefore a Savage reset is not required to reproduce this failure; a normal
  display-mode/lease cycle suffices. Actual fault/reset paths still require
  separate containment and recovery evidence.
- The second attempt explicitly logged `revalidate layout=1` at generation
  39039. This is reuse of a preserved cache key, not cache invalidation. The
  supplied excerpt contains no surrounding mode-entry/reset records that name
  the exact UI action. The lead must correlate the full capture before
  attributing the transition to a particular game/menu or earlier change.

## Implemented admission policy

| Area | Change |
| --- | --- |
| Savage lease/mode transitions | Recalculate the owned heap under the display pin and reuse functional evidence. No minimum raster, framebuffer readback, scratch allocation or marker transaction on this path. Same-generation revoke/restore also rebinds. |
| Savage worker completion | Publish hardware/claim cleanup before marker retries and buffered diagnostics. Another mode can rebind the same device while those records finish. A required retry after a real fault runs on the background worker; QUERY does not execute or wait for it. |
| Savage fault reporting | Emit one deferred quarantine record with the real fault class, containment and `recovery=driver_reset`; reflect the loss in the qualification report. Retain the existing driver's idle/reset and resource-retention rules. |
| 3D raster checks | Minimum/coverage/color/depth/COPY reference differences become diagnostics under the production policy for Savage, i810, Intel gen2, Radeon, Matrox, Mach64, SiS, UniChrome, 3dfx, VMware SVGA and ViRGE. Actual guard damage, missing ownership, engine/event timeouts and failed restoration retain their fault paths. |
| 3D marker handling | Persistence errors/history are recorded without revoking functional admission. Shared owners exclude marker transaction latency from their engine-test budgets. Shutdown cancellation still cancels work. |
| 2D saved-block/write checks | fbdev and the audited family probes record raster differences without disabling the engine, write transport or offscreen cache. A nonwaiting counter is drained by the registry outside the presenter. Hardware configuration checks and actual I/O/completion errors still decide containment. |
| 2D marker CLEAR | Persistence failure no longer stops/quarantines a healthy accelerator. Declared 3D attempt history does not veto 2D activation, including at cold boot. The separate cold 2D ASD BEGIN policy remains. |
| T23 report inspector | Accept the current trusted-target records and the current ten-step trace. Report pixel/precision/marker differences in `diagnostics`; keep image/capture provenance, device identity, functional admission, guard, restoration and real-fault checks. Playability still requires measured lead review. |

The existing private per-family strict-oracle booleans are enabled explicitly
by host fixtures that test the software reference and fault classifier. They
default to false and have no production assignment enabling them. New gate
regressions exercise that production policy as well as actual faults.

Successful Savage boot admission now names
`reason=command_completion_guards_restore`; raster failure bits remain in the
`minimum_result` records with `oracle=diagnostic`. Cached admission names
`source=functional_cache probe=skipped hardware=1`. A marker diagnostic may
coexist with qualified hardware.

The existing cold-start client allowance (5 s), 2D mode-readiness allowance
(2 s), runtime heap-reservation retry and engine watchdogs are unchanged.
Host evidence proves absence of repeated probe work and bounded ownership
setup; it does not measure the T23's new mode-switch latency.

Implementation and host verification are recorded in
`build/codex/fx-3dgate-report.md`. The lead must validate the final image on T23;
no image or guest run is part of this implementer's evidence.
