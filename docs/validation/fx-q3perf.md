# Quake III Savage submission cost

Directive: [fx-q3perf](../directives/fx-q3perf.md). Research checked on
2026-11-15 before implementation. Host measurements are not T23 frame rates.

## Sources and implementation decisions

- [Linux Savage BCI](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100),
  [state verifier](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_state.c?h=v6.1.100),
  and [definitions](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_drv.h?h=v6.1.100):
  checked the pinned local copies. Exact upstream URLs could not be fetched
  through the browsing proxy. `savage_dma_flush` sends SETREG(0x51), a bus
  address tagged with SAVAGE_DMA_PCI (1) or SAVAGE_DMA_AGP (3), then
  BCI_CMD_DMA | (even_word_count / 2 - 1). Commands require 8-word start
  alignment and even length, padded with BCI_CMD_WAIT. Fake DMA still writes
  every word through MMIO; it is not hardware DMA. Keep transactional
  verification before publishing any device command.
- [X.Org Savage manual](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man4/savage.4.html)
  and [upstream DRI Savage notes](https://dri.freedesktop.org/wiki/S3Savage/)
  were researched online. Command and vertex DMA are mutually exclusive.
  The T23's 5333:8c2e is **SuperSavage IX/C**, not the older Savage IX/MV
  (8c12/8c13), on which command DMA is unsupported. Upstream specifically
  reports SuperSavage vertex DMA lockups.
- [X.Org initialization](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/xf86-video-savage-2.3.9/src/savage_driver.c),
  checked in the lead's read-only source at
  `build/downloads/f7-sources/xf86-video-savage/xf86-video-savage-2.3.9/src/savage_driver.c:1598-1602`,
  forcibly clears **both** CommandDMA and VertexDMA on S3_SUPERSAVAGE.
  This overrides the general manual and the kernel's generic DMA capability.
  The [existing errata record](../design/savage-3d-architecture.md#8-errata-and-supersavage-specific-workarounds)
  records the upstream disabling commit `4629f97`. Exact online source fetches
  were blocked; the local original source is the authority for this decision.
  Retain the original Linux fake-DMA/PIO path, with neither AGP command DMA
  nor vertex DMA enabled. This is the directive's chip-specific condition,
  not permission to activate a generic DMA path that upstream disables.
- [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/):
  checked the complete local Savage DRI source. There is no `savage_tris.c`
  in this release: vertex emission lives in `savagetris.c` and its templates.
  `savage_xmesa.c` explicitly disables vertex DMA on S3_SUPERSAVAGE.
  `savageSwapBuffers` queues a hardware blit and limits lag using the prior
  swap event; `sync_frames` optionally adds a current-frame wait. Do not
  introduce glFinish into the ordinary double-buffer swap.

The current owner synchronously fences submitted streams before returning
shared registers and power to 2D. That proof also underlies logical DRM event
completion, CPU texture updates, guard reads and retirement. Removing it
requires replacement completion/lifetime proofs at all those boundaries.
Keep these fault-containment requirements. Setup of the shared write mask
can join the verified stream, and restoring the mask and bitmap descriptors
can share one fence, with all the original readbacks still required. These
changes remove two redundant full-engine fences per single-window command
submission. Two proofs remain: drawing completion and shared-state restoration.
Fully asynchronous submission would also have to replace the logical event
completion and retirement model; it is not obtained by removing these checks.

Presentation already comprises two hardware blits: Mesa BACK to private FRONT,
then the lease-authenticated FRONT to visible scanout. `device.copies` counts
the latter GPU operation. Guard/pixel diagnostics read small VRAM regions;
there is no full attachment CPU readback in this path. The display-watchdog
task executes the copied DRM requests, so its CPU accounting includes GPU
submission and waiting. Its utilization is not evidence of desktop composition.
The compositor already refuses frames during a lease, but retained damage
still creates visual wake deadlines; those deadlines should sleep until return.

Windows 98 Resource Kit (the supplied read-only extraction),
`wrkc26_5.htm:10-28` and `wrkc28_8.htm:73-84`, distinguishes accelerated
driver drawing from generic DIB rendering and retains compatibility fallbacks.
The submission optimization preserves the existing failed-probe, guard,
hang/reset, quarantine and retained-resource paths. No memory limit changes
or new rendering capability are implied by a faster completed submission.

## Changed behavior

- The first bounded Mesa stream window writes the shared mask setup before
  the verified payload, using the window's existing closing fence. Later
  windows preserve the mask, including a masked clear split at a window
  boundary. The drawing claim is retained across presenter yields.
- The Mesa-only restore combines write-mask and bitmap-descriptor commands
  into one seven-word packet. Completion and all five halfword readbacks
  precede tile/power restoration and owner release. Qualification's original
  packet sequence is unchanged.
- The close/close-refused record gains a separate `mesa cost` line for
  submission, transfer and presentation wall time, completed idle waits and
  nested poll time. Open-time heap initialization is excluded. These counters
  include scheduler yields; they are not CPU-time counters and are not additive.
- Covered desktop damage, cursor animation and pointer trails no longer
  schedule frame wakes. The compositor exits before pointer/fence work;
  damage is retained and repainted on return. Input, liveness, close, storage
  and other service deadlines remain live. The display worker still services
  authenticated DRM calls and sleeps on its existing request wait queue.

No vendored file changed. Linux's original staged verifier, fake-DMA emitter,
event wrap and private-target preflight remain intact. No public ABI/SDK
header changed. Exact before/after counts and host results are recorded in
`build/codex/fx-q3perf-report.md`.

## Host evidence

The same production fill/restore oracle on baseline `153dcb8e6` and the
working tree uses 23 versus 19 MMIO words and eight versus four event reads
(four versus two completed fences), with identical pixels and restoration.
The resident-texture WGL replay emits 345,608 words and 42 GPU submissions
over eight 2,000-triangle frames, with zero software spans/readbacks.
The PIII submission/guard model reports its bus/fence assumptions explicitly;
it does not model game CPU, PIII TNL, raster time or scheduler contention.

Mesa/WGL UBSan, seven focused renderer/owner checks, three desktop performance
checks, the focused lease idle-policy gate, i686 object/symbol checks and log
record bounds pass. Default Mesa/WGL ASan functional cases reach PASS but
LeakSanitizer fails at exit because it cannot inspect threads in this sandbox.
The additional full desktop gate fails its shortcut-root fixture expectation;
the focused lease gate passes. Broad native qualification models were
interrupted; no full host-suite or hardware-performance pass is claimed.

No reproducible primary-source Quake III result for this exact machine,
resolution, settings and Mesa 7.11.2 was found. A numeric Linux parity claim
requires a matched measurement; modeled bus costs cannot establish it.
