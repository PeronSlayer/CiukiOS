# Audio interrupt acknowledgement through lifecycle transitions

Research and implementation decision, 2026-11-26; directive
`docs/directives/fx-irqack.md`. This extends the fx-irqstall fix.

The audio registry member owns accessible registers and its driver context until
IRQ detach completes. READY is a playback admission flag, not permission to
acknowledge a pending source. Dispatch the existing chip acknowledgement
while the member is attached, including shutdown, suspend, resume and retained
quarantine. Apply the same rule to the legacy AC'97 member and native network
dispatcher. Keep DMA progress and worker service conditional on operational
state; acknowledgement must not restart an engine.

## Primary sources checked before implementation

- Linux v6.12 [cmipci.c, lines 1416–1445](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cmipci.c#L1416):
  read INT_STATUS, toggle the reported channel enables in INT_HLDCLR before
  considering stream-running flags.
- Linux v6.12 [es1968.c, lines 1948–1988](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1968.c#L1948):
  acknowledge the Maestro event independently of stream service.
- Linux v6.12 [ali5451.c, lines 830–902](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ali5451/ali5451.c#L830):
  AINT writeback occurs outside the voice-running branch.
- Linux v6.12 [EMU10K1 irq.c, lines 12–161](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/irq.c#L12)
  and [emu10k1x.c, lines 750–798](https://github.com/torvalds/linux/blob/v6.12/sound/pci/emu10k1/emu10k1x.c#L750):
  dispatch pending causes and write IPR back regardless of playback admission.

## Lifecycle audit of the other audio families

The following are the versions pinned by the ports. Their acknowledgement
paths were checked against the native wrappers and the complete donor units.
The change removes the shared dispatcher's family allow-list; it does not
change each engine's supported-source mask or its upstream handler.

| Family / entry | Linux v6.12 source and line | Result |
| --- | --- | --- |
| ICH, SiS7012, nForce, ALi5455; native and historical AC'97 | [intel8x0.c:697–776](https://github.com/torvalds/linux/blob/v6.12/sound/pci/intel8x0.c#L697) | Native halt already avoids upstream `ichdev->suspended` (fx-irqstall). Historical `ac97_irq` now writes back SR while attached even when not ready or stopping. |
| VIA686 / 8233, native and historical SGD | [via82xx.c:616–709](https://github.com/torvalds/linux/blob/v6.12/sound/pci/via82xx.c#L616) | Channel status is acknowledged outside the stream-running branch. Neither native `ack` nor historical `via_ack` has a lifecycle gate. |
| YMF724/740/744/754 DS-XG | [ymfpci_main.c:772](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ymfpci/ymfpci_main.c#L772) | STATUS acknowledgement precedes the native rearm condition. The halt sets `inhibited` before sleeping; no ready/suspend acknowledgement gate. |
| ES1370 / 1371 and Ectiva | [ens1370.c:2267–2301](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c#L2267) | SERIAL enable toggle and MIDI drain occur before period callbacks; `at_ack` has no lifecycle gate. |
| Trident DX/NX and SiS7018 | [trident_main.c:3650–3744](https://github.com/torvalds/linux/blob/v6.12/sound/pci/trident/trident_main.c#L3650) | AINT bank writebacks are not conditional on active stream service; `at_ack` has no lifecycle gate. |
| Solo-1 ES1938 | [es1938.c:1564](https://github.com/torvalds/linux/blob/v6.12/sound/pci/es1938.c#L1564) | Audio status read and mixer IRQ clear are independent of `active`; native `am_solo_ack` does not test sleep/readiness. |
| Vortex AU8810/8820/8830 | [au88x0_core.c:2403](https://github.com/torvalds/linux/blob/v6.12/sound/pci/au88x0/au88x0_core.c#L2403) | Upstream tests the hardware IRQ-enable bit before source writeback. Native wrappers do not skip for a software ready/suspend flag. Preserve the hardware test. |
| Maestro3 / Allegro | [maestro3.c:1607](https://github.com/torvalds/linux/blob/v6.12/sound/pci/maestro3.c#L1607) | ASSP status is clock-qualified; HOST_INT_STATUS is written back independently of each stream's running flag. |
| CS4281 | [cs4281.c:1730](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs4281.c#L1730) | HISR identifies sources; HDSR consumes DMA causes and HICR issues EOI. The wrapper has no software lifecycle gate. |
| SB16 / AWE PCM | [sb16_main.c:374](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb16_main.c#L374) | Mixer 82h selects the 8/16-bit DSP acknowledgement reads before DMA-mode service. Included in the attached-member rule; ISA handler is removed before resource release. |

The EMU10K1 port's existing 64-read per-entry IPR bound remains unchanged.
It bounds an interrupt storm rather than skipping acknowledgement because
playback is stopped. No new panic or IRQ-chain policy is introduced.

## Network audit

`netif_irq` had the same admission error for **all** native network members:
not running, stopping or quarantined bypassed the driver's source handling.
Operational service now also requires ready and not suspended. An inactive
but attached member still runs the existing bounded top half, while packet
service notification and worker wakeups remain disabled. Polling-only test
and operational paths keep their existing direct-call behavior.

The individual top halves have no ready/running/suspend gates: NE2000/8029
(ISR W1C), RTL8139 (ISR W1C), PCnet (CSR0 W1C), e100 (SCB status W1C),
e1000 (ICR read-clear), 3Com 3c90x (AckIntr plus masking until TxStatus drain),
Rhine (ISR W1C), and Tulip (CSR5 W1C). Their hardware protocols are unchanged.
The register/DMA fixture covers their pending sources during stop, suspend,
quarantine and ready revocation, with no packet I/O or sleeps in the ISR.

Forcedeth, r8169 and SiS900 use `nlc_native_interrupt`. It also suppressed
raw status/mask acknowledgement when `closing` or not `opened`. Allow that
raw top half while attached; it needs the retained port recipe and mapping,
not Linux packet buffers. `ndo_stop` and resource teardown still disable
hardware first and clear `driver_context` before freeing its owner; the NULL
guard continues to cover the final interval before registry detach. Their
upstream worker callbacks remain gated. This matches the lifetime requirement
in Linux's [free_irq documentation](https://docs.kernel.org/core-api/genericirq.html):
device sources must be disabled before shared-handler removal, which waits
for executing handlers. No registry/chain timing or quarantine limit changes.

## CS46xx HISR and HICR

Cirrus/Crystal's [PCI Audio Design Guide for Embedded Systems](https://www.alsa-project.org/files/pub/datasheets/cirrus/embedded_audio_spec.pdf),
section 3.7.5, pages 36–37 (also available from the
[ALSA mirror](https://sunsite3.icm.edu.pl/packages/linux-alsa/manuals/cirrus/embedded_audio_spec.pdf)),
documents the CS4280 DSP interface: reading HISR consumes source bits and
clears INTENA after the read. HICR CHGM enables replacement of INTENA with
IEV; writing 3 issues EOI, writing 2 disables interrupts. Reading HICR bit 0
observes INTENA without HISR's side effects.

The guide names CS4280; applying this to the CS46xx DSP family is an inference
corroborated by the family drivers, rather than claimed as a register description
in every part's product bulletin. FreeBSD's [device table, lines 185–189](https://github.com/freebsd/freebsd-src/blob/releng/14.2/sys/dev/sound/pci/csa.c#L185)
assigns CS4280/CS4614/CS4622/CS4624/CS4630 the same handler; CS4610/11
and CS4615 also use it. Linux v6.12
[cs46xx_lib.c, lines 1324–1422](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cs46xx/cs46xx_lib.c#L1324)
reads HISR once, services that snapshot, then writes HICR CHGM|IEV, including
its IRQ_NONE path. FreeBSD releng/14.2
[csa.c, lines 439–444 and 530–565](https://github.com/freebsd/freebsd-src/blob/releng/14.2/sys/dev/sound/pci/csa.c#L439)
passes its single HISR snapshot to child handlers because it is consumable.
OSS [oss_cs461x.c, lines 558–627](https://github.com/Open-Sound-System/OpenSoundSystem/blob/master/kernel/drv/oss_cs461x/oss_cs461x.c#L558)
also uses one snapshot and HICR=3.

The glue's HISR pre-read therefore loses the original event before upstream
sees it. Remove that pre-read for CS46xx and use the complete Linux handler's
sequence, including EOI on a peer's interrupt. CS4281 retains its separate
HISR/HDSR protocol. Model HISR read side effects and keep HICR EOI separate
from source consumption.

Other vendor documents searched: [CS4610/11 DS241PP4](https://www.alsa-project.org/files/pub/datasheets/cirrus/4610.pdf),
[readable CS4610/11 mirror](https://sunsite3.icm.edu.pl/pub/Linux/alsa/manuals/cirrus/4610.pdf),
[CS4614 DS292PP3](https://www.alsa-project.org/files/pub/datasheets/cirrus/4614.pdf),
[CS4622/24 PI293PP1](https://datasheet.datasheetarchive.com/originals/distributors/Datasheets-7/DSA-136552.pdf),
and [CS4630 DS445PP1](https://d3uzseaevmutz1.cloudfront.net/pubs/proDatasheet/cs4630-1.pdf).
CS4610/11 (p. 16), CS4614 (p. 14) and CS4630 (section 4.5, p. 19)
describe the interrupt interface generally, without HISR read semantics;
CS4622/24 is only a product summary. The [ALSA Cirrus datasheet index](https://www.alsa-project.org/files/pub/datasheets/cirrus/)
led to the embedded interface guide. Direct statics.cirrus.com access failed;
the Cirrus CDN copy of CS4630 was readable. Searches covered
CS4610/11/12/14/15/22/24/30 HISR, HICR and programming manuals; no separate
CS4612/CS4615 register programming manual was found. The change uses the
existing shared upstream handler for the whole family, without importing a
CS4280-specific playback or capture register map.

The read-only Windows 98 Resource Kit `wrkc24_4.htm`, "Correcting Problems
with Other Devices" (PCI Code 11 / IRQ Steering), distinguishes IRQ routing
from device driver operation. It supplies no HISR/HICR programming semantics;
the acknowledgement decision uses the vendor guide and the primary driver
sources above. No Resource Kit text or code is imported.

## nForce

Preserve Linux v6.12 [intel8x0.c, lines 746–776 and 3140–3147](https://github.com/torvalds/linux/blob/v6.12/sound/pci/intel8x0.c#L746):
nForce selects buggy_irq=1. The handler claims nonzero GLOB_STA even without
a recognized engine bit (zero and all-ones still return IRQ_NONE). Thus it
can claim peer interrupts and prevent the shared line's unclaimed counter
from advancing. The workaround stays enabled as directed; do not force
buggy_irq=0. This supersedes the older own-source-only nForce sentence in
`f4-audio-second-set.md` for the native upstream provider.

## Round 2 regression review

The framework network model exercises READY revocation, not-running, stopping,
suspended and quarantined independently. Each case must refuse detached access,
acknowledge an attached source once, leave packet I/O and sleeps unchanged, and
neither publish pending service nor wake an initialized worker wait queue.
Normal polling after readmission must still deliver the queued packet. Linux
NIC glue separately exercises closing-while-open and closed-without-closing,
so either lifecycle flag alone must preserve attached source acknowledgement.

The full audio and network source suites also validate the global hardware
ledger. Their existing failures concern the Cirrus, Intel gen3 and Trident
video match tables, not an audio/network IRQ interface. Integration requires
`scripts.hwledger.build_families(root)` to return an empty error list and
ledger families covering the matched video IDs. Audio acknowledgement needs
no new xddx/DRM service or public ABI for that dependency.

## Round 3 ownership review

The Linux NIC raw top half does not dereference `netdev`, SKBs or DMA rings.
`nlc_native_stop` keeps the context and port recipe alive through `ndo_stop`,
donor removal and allocation release, then clears `driver_context` before
freeing the context record. Donor `pci_iounmap` calls reach
`nlc_linux_iounmap` in `netlinux/platform.c`, which validates the mapping but
deliberately leaves the actual revoke to `net.c:stop_locked`. That revoke
follows IRQ-chain removal. Consequently the attached raw top half retains
accessible registers even after donor packet allocations have been released;
after the context is cleared it refuses access. This is the local ownership
proof for the shared-handler lifetime rule in the Linux documentation above.

No additional donor unit or xddx/DRM interface is required for this lane.
The existing complete-unit compilation, relocatable links and namespace
audits cover its donor dependencies; the outstanding video ledger mismatch
is an integration dependency, with no change to IRQ acknowledgement policy.
