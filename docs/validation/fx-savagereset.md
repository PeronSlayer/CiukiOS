# Qualified Savage display recovery

Research checked on 2026-11-16 for `docs/directives/fx-savagereset.md`.

Primary references:

- X.Org [xf86-video-savage 2.3.9 release](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `src/savage_driver.c`: `SavagePreInit` (1972–1980), `SavageWriteMode`
  (2451–2907), `SavageGEReset` (4369–4469); `src/savage_accel.c`,
  `SavageInitialize2DEngine` (105–243). The release is cached read-only at
  `/home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/xf86-video-savage/xf86-video-savage-2.3.9/`.
  Online source mirrors: [driver](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c),
  [acceleration](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_accel.c).
- Linux [v6.1 savage_bci.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c),
  `savage_dma_reset` and the FIFO/event waits, cached under
  `/home/peronslayer/Desktop/CiukiOS/build/downloads/f7-sources/linux-6.1-savage/`.
  DMA reset here is software page/event bookkeeping, **not a hardware reset**.
- Linux [savagefb_driver.c](https://raw.githubusercontent.com/torvalds/linux/master/drivers/video/fbdev/savage/savagefb_driver.c),
  driver version `0.4.0_2.6` (the auxiliary local cache has SHA-256
  `d775e35eae3bb5443927be1e1b3884f79ce42bf4fd9bd4c61041a0bb233c7647`),
  `savage_init_hw`: CR66 bit 1 and CR3F bit 3 pulses, 10 ms asserted and
  10 ms deasserted each. The existing CiukiOS gated CR3F implementation also
  follows [S3 RE046-B](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf),
  CR39/CR3F/CR6F. CR3F's other reset bits must not be pulsed incidentally.

Repository comparison and implementation decision: the normal stop already
pulses CR66, but an unsuccessful idle proof leaves engine memory leases
quarantined, while firmware-family quarantine prevents VBE from running at all.
The new recovery step explicitly hands stopped CPU access leases to the reset
owner with fresh registry generations; it does not release GPU target memory
until reset and strict whole-engine idle are proven. The BIOS request mutex
proves the video VM stopped at both handoff boundaries. A video-entry gate
excludes new video calls during reset; the mutex is released before taking the
presenter, preserving the kernel lock order and allowing input/APM scheduling.
Shared broker corruption, live native owners, stale generations and other
devices' claims still refuse.

Use X.Org's protected mode-write recipe with writer containment before display
register mutation: blank output, reset both engine domains, disable the
BCI/shadow writer, prove strict idle, disable streams, then restore the desktop
with the existing VBE set/info/current-mode transaction. The ordinary
production activation reprograms and tests 2D after commit. No guessed clocks,
panel timings or framebuffer geometry are programmed by reset. A failed reset
can fall through to text only when an independent strict observation proves
the writer idle; an uncontained writer still forbids CPU or firmware framebuffer access.
Reset and firmware retry budgets are finite per boot. Hardware qualification
remains the lead's responsibility; host models do not establish T23 behavior.

The selected X.Org release restores through `SavageWriteMode(..., FALSE)`;
it has no separately named `SavageRestore` function. Non-mobile families
preserve MM8200–MM820C across the timeout reset, as `SavageGEReset` does;
the MX and SuperSavage paths leave those firmware-owned controls alone.
The reset uses one verified pulse per engine, rather than X.Org's up to nine
GE attempts: failed readback/strict idle retains containment. Both the driver
and broker allow at most two full reset attempts per boot. A failed full reset
retires the old activation so watchdog stops cannot pulse that old activation
again through revoked MMIO. Reinitialization consumes a fresh production
marker and BCI pixel self-test only after a graphical commit; text recovery
does not rearm 2D. A retained cold failure marker still blocks acceleration.
Each broker mutex admission has a 2,000 ms deadline. A failed return admission
retains the video gate and access claims. The caller is told whether reset
already admitted a framebuffer change and ends that transaction on handback
failure; no stuck `changing` flag is left behind.

Host evidence: `tests.host.test_savage_reset` passes hang/reset/reinitialization,
quarantined firmware, failed safe reset, dead MMIO, partial idle, frozen clock,
stale/live access, broker deadlines, video-entry exclusion and failed readback.
`tests.host.test_savage_family` exercises the reset for all 22 registered PCI
IDs, including a model that destroys the non-mobile memory controls on reset.
`tests.host.test_presenter_display.PresenterTests.test_mode_transactions`
passes desktop retry ordering, firmware quarantine, safe text fallback,
uncontained-writer and busy-owner refusal, and failed broker handback cleanup.
Production i686 translation units and global-symbol uniqueness checks pass.
