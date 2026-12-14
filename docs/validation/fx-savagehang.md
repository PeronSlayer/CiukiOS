# Savage fault teardown, event ordering and 2D recovery

## Sources and implementation decision

Research checked on 2026-12-02 before implementation:

- Windows 98 Resource Kit, chapter 24, Display Driver Overview,
  `build/rskt/wrkc24_3.htm` (owner's read-only extracted text): the DIB engine
  supplies software operations alongside the display minidriver's hardware
  operations. This is the Windows 98 model, not NT's display recovery model.
- [Microsoft DirectDraw surface restoration](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore):
  a lost surface requires explicit restoration; restoring 2D does not make a
  failed game's surfaces or context valid again.
- [Linux Savage BCI](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100),
  matching `third_party/linux-savage-drm/savage_bci.c`: emit skips zero,
  increments the wrap count and coordinates with X through status word 1023.
  Register and shadow waits compare tags modulo 16 bits and wait on older
  observations rather than treating them as hardware faults.
- [Linux DRM file release](https://kernel.googlesource.com/pub/scm/linux/kernel/git/gregkh/driver-core/+/52afe190ff034f25546fb0a2cb7380dcb896d371/drivers/gpu/drm/drm_file.c):
  file teardown destroys per-file state and returns success independently of
  the last-close hardware restoration step.
- [Mesa 7.11.2 savageioctl.c](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/savage/savageioctl.c)
  and [savage_xmesa.c](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c),
  compared with the pinned sources: event ioctl failure exits the application;
  swaps wait on the previous swap event; context destruction frees CPU objects.
  The original release is also available in the
  [Mesa source archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/).
- [X.Org Savage driver](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_driver.c),
  compared with pinned 2.3.9 `SavageGEReset`, `ShadowWait` and `savage_dri.c`
  wakeup/block handlers: the reset pulses CR66 bit 1 and restores descriptors;
  X and DRM serialize their shared event counter under the DRI lock.

The CiukiOS Mesa verifier has a separate logical event namespace per client,
including Linux's wrap counter. Only the shared 2D owner emits physical ring
tags. The DDX receives/returns the same physical counter around shadow waits;
those waits are disabled while a ring entry, event or unfenced stream exists.
Game and desktop clients therefore do not independently allocate physical tags.

Keep the physical ring's exact issued-tag validation, but wait on observations
older than its oldest pending tag using Linux's half-range comparison. Such
observations neither complete work nor extend its deadline. Zero remains a
fault here: firmware mode changes exclude submissions, so Linux's BIOS-zero
success assumption cannot prove a live CiukiOS packet completed. Future tags
which were never issued and dead MMIO remain faults. Ring tickets are 64-bit;
the bounded ring spans far fewer than half the 16-bit physical namespace.

A lost Mesa client's CPU verifier and file state can close independently of
GPU health. Retain its AGP binding, attempt markers and quarantined VRAM until
the owning driver's existing idle-proof path can retire them. Transient close
contention remains retryable. Never recover the failed 3D service itself.

The November DDX migration replaced the independent CR3F reset with upstream
`SavageGEReset`, but left the old reset diagnostics unwritten. Record the
upstream reset and its actual CR66/readback evidence. Recovery must run from
the normal record worker without a mode change, perform the production 2D
activation/self-test, and record the first desktop drawing operation after it.

## Trial evidence and qualification

The complete upd13b trial evidence shows reset status becoming strictly idle
and a later successful 2D activation. The old `applied=0/step=none` fields do
not establish that no reset ran. The repeated refused close is confirmed.
The event mismatch alone cannot distinguish a stale read from a hardware
counter regression; host replay qualifies handling, not the silicon cause.
Private logs and self-test media remain in the lead's read-only evidence tree.

Host regressions cover the complete production reset/worker activation and
subsequent framebuffer drawing without a mode change (under two seconds in
the bus/clock model). The compositor replay separately removes capabilities
mid-drag, then returns them in the same generation: its cursor/cache setup
and engine drawing resume, and every checked scanout matches the software
oracle. `desktop.c` acknowledges the loss notification each turn;
`compositor.c` queries capabilities each frame and calls `desk_accel_reset`
when they return. No desktop production change is needed for that path.

The lost-client regression calls the reaper 100 times after terminal close:
one close record, no driver re-entry, CPU file/verifier gone, unsafe claims
still quarantined; a later full idle proof retires those claims. MMIO and
shadow event replays cover older observations, later completion, ffff-to-1
wrap, unchanged deadlines, persistent-stale timeout, zero, future tags and
dead reads. These are host observations, not silicon qualification.

Required hardware check: a long Quake III Arena session, both menu and match,
followed by exit and desktop drawing. Include a forced render3d fault without
a mode switch: within seconds require a successful 2D activation/self-test
and subsequent accelerated desktop drawing, one terminal client-close record,
no close flood, and no new 3D admission for the lost service. A reset failure
must instead retain unsafe claims and report register status and the error.

## Integrated review correction

[fx-u13savage](fx-u13savage.md) makes service-only, nontransient close failure
terminal as well as device loss, retaining only GPU cleanup metadata. It adds
a connected Mesa/fbdev/two-owner recovery replay; the earlier direct-hang
recovery test with a substituted 3D stop did not establish parked-claim release.
A diagnosed fault keeps attempt markers even after the CPU file is destroyed.
