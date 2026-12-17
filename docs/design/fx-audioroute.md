# AC'97 admission, firmware routes and 440MX DMA cache policy

This implements the six decisions in `docs/directives/fx-audioroute.md`.
The complete upstream Intel/VIA controllers now bind through the native
platform provider. The historical native routing/idle proof remains the
admission gate; the shared cyclic backend owns publication, copied capture,
IRQ membership and suspend/rebuild. Round 4 below supersedes the earlier
phase descriptions of unfinished selection.
Use Linux v6.12, the pin already used by Crystal and Maestro3. Preserve complete
upstream reference units, their notices, hashes and a source snapshot in
`third_party/linux-audioroute/`; all native adaptations are listed in PATCHES.md.

Primary sources and resulting decisions:

- [Linux intel8x0.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/intel8x0.c):
  match all 23 controller IDs and the DEVICE_INTEL / ICH4 / SIS / NFORCE / ALI
  layouts. MCP04/CK804/MCP51 use the existing nForce transport. 440MX requires
  noncached PCM DMA (`fix_nocache`); AMD-768/8111 use the Intel layout.
- [Linux via82xx.c](https://github.com/torvalds/linux/blob/v6.12/sound/pci/via82xx.c):
  every 3059 revision is admissible, with unknown revisions using VT8233;
  revision 40h remains the VT8233A multichannel transport.
- [Intel ICH6, 301473-002](https://www.intel.com/content/dam/doc/datasheet/io-controller-hub-6-datasheet.pdf),
  sections 7.1.43/47, 10.1.16/27 and 16.1.18;
  [ICH7, 307013-003](https://www.intel.com/content/dam/doc/datasheet/i-o-controller-hub-7-datasheet.pdf),
  D30IP/D30IR and LPC routing registers;
  [ESB2, 313082-001](https://www.intel.com/content/dam/doc/datasheet/631xesb-632xesb-io-controller-hub-datasheet.pdf),
  sections 12.1.60/65 and 19.1.18: audio is D30:F2. Read the enabled RCBA
  (LPC F0h, 16-KiB alignment), temporarily claim/map the register page UC,
  compare D30IP[11:8] with the function's pin, decode that pin's D30IR nibble
  at 3142h, then read PIRQ A-D at 60h-63h or E-H at 68h-6Bh. Reserved values,
  unavailable mappings, disabled PIC routing and nonlevel ELCR refuse audio.
  No routing register is written. No assumption that firmware retained PIRQB.
- [Intel 6300ESB, 300641-004](https://www.intel.com/content/dam/doc/datasheet/6300esb-io-controller-hub-datasheet.pdf):
  AC'97 is still D31:F5 with PIRQB, not the later D30:F2 topology.
- [Linux x86 PCI irq.c](https://github.com/torvalds/linux/blob/v6.12/arch/x86/pci/irq.c),
  `pirq_amd756_get`, and AMD's [AMD-8111 data sheet 24674, rev 3.00](https://device.report/m/5c7bf0071e5006ed966ce31d67c8da28f49d5182258f7f28458e6edd72393bfa.pdf),
  section 3.4.2.1: AMD routes are four nibbles at 56h/57h. Accept the
  740b/7413/7443 router IDs from Linux plus the documented 746b AMD-8111
  function. Validate the BIOS $PIR router identity, pin bitmap and ELCR
  (since fx-vmpolish the pin-bitmap and link-range limits give way to the
  interrupt routing layer's confirmation: see "Shared rule" below).
  The router readback is shared by every audio transport; no steering writes.
  440MX uses the same firmware $PIR proof with Intel's config-byte router.

The kernel has an alias checker, but no RAM cache-attribute setter (the AGP
compat setters are no-ops). Add a bounded kernel-only service for exclusively
owned, stopped DMA pages below 16 MiB. Keep that zone on 4-KiB page tables
at boot (at most three extra tables / 12 KiB versus PSE; no memory limit is
changed). Existing kernel PDEs remain immutable across address spaces.
Validate the entire range and refuse extra kernel aliases before changing it.
With interrupts excluded, disable caching, WBINVD, change the direct-map PTEs,
invalidate translations including globals and WBINVD before restoring CR0.
This follows [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
Vol. 3A cache-type transition rules and the existing MTRR transition sequence.
Use UC (PCD|PWT), which avoids a PAT/WC CPU requirement. Restore WB only after
stop proof and before PMM release. A failed restoration retains ownership.
On CPUs with PAT, require entry 0=WB and entry 3=UC before a transition;
reject a leaf with its PAT-index bit set. No PAT MSR is rewritten.
Apply it to playback payload/BDL and copied capture/BDL; failed partial setup
must unwind, and unproved stop must retain UC pages in quarantine.

No public ABI, SDK records, panic paths, hardware tiers or firmware licensing
claims are added. Register Crystal and shared Linux DRM sources in credits,
About data, release inventory and CD source coverage. Keep the existing ESS
WHENCE "Licence: Unknown" statement unchanged.

The Windows 98 Resource Kit, chapter 24, "PCI Devices", describes firmware
IRQ tables and separates fixed PCI link identity from ISA IRQ reassignment.
This lane validates that identity and the current assignment; dynamic IRQ
steering remains outside the directed read-only audio admission policy.

Host fixtures must check literal register routes (including remapped E-H),
every admission ID against the upstream snapshot, all VIA revision bytes,
AMD nibbles/invalid links/identity, cache transition order and atomic refusal,
capture reopen/cleanup/quarantine, and the inventory. Physical audibility,
firmware routes and 440MX erratum relief require lead board/tester evidence.

Round 2 admission audit: a floating-bus ELCR read (FFh) is not proof of a
level-triggered IRQ. Intel ICH6 and ICH7, sections 10.4.10–11 in the data
sheets linked above, require ELCR1[2:0] and ELCR2[5,0] to be zero. Thus FFh
cannot be a valid register image. Refuse that read in both the native Intel
route and the shared PCI route before DMA admission. Model valid level bits
as F8h/DEh, and test every byte value on both ELCR banks, as well as every
AMD router nibble and each IRQ assignment. This adds no steering writes.

## Whole-source integration (continuation round 3)

The continuation strengthens the boundary above: preserved reference files
alone do not satisfy it. Bring up the complete v6.12 VIA and Intel translation
units, without cutting out hardware paths. Use the same private Linux/ALSA
adapter pattern as Crystal/Maestro3. Keep the existing transports selected
until replacement ownership, stop/quarantine, capture rebinding and independent
register models pass; compilation alone cannot authorize selecting a driver.
The adapter must expose missing services explicitly, never use success-returning
placeholders for DMA, codec slot allocation, IRQ ownership or device lifecycle.

Use the exact upstream AC97 register and codec declarations to prevent private
layout/constant guesses. Retain the existing firmware route proof and 440MX
cache leases around any replacement transport. Native publication stays fixed
at 48-kHz signed-16 stereo; optional ALSA endpoints are internal objects rather
than a new public ABI. Source/namespace checks must include whole objects before
link-time garbage collection so uncalled paths cannot hide unresolved services.
The Linux sources linked above define the required service surface; the Intel
manuals and Resource Kit continue to govern firmware ownership. This phase
adds no dependency on a graphics lane or the xddx ABI.

The whole-source build uses two generated working copies, with all source paths
retained and six explicit substitutions recorded in PATCHES.md. Four replace
Intel's unbounded stop loops with a 10,000-read budget; failure retains ownership
and never resets DMA. The fifth makes the ALi bit-31 reset constant unsigned
(the all-ID model exposed signed-shift UB). The sixth skips VIA channel_reset
for an uninstantiated optional SPDIF device with no port. The VT8233A model
without SPDIF exposed the original port-zero access. Original source/archive
bytes remain available and independently hash-checked.

The required native platform interface is explicit in
`src/kernel/drivers/audioroute/internal.h`: allocation/free, read-only D0 and
function-lease admission, already-owned BAR leases, master publication, bounded
configuration reads/writes, DMA allocation/release with cache/pin ownership,
all-engine stop proof, saved-state restoration and codec-board quirks. Before
posting config/master writes the context becomes touched, even on failed
readback. Failed stop/restore/release is permanently quarantined. A full
substream chain and control table are retained; unsupported requested quirks
must fail registration, including upstream call sites that ignore that return.
The native publication contract stays 48-kHz S16 stereo; the upstream clock
module option is set to 48000, rather than inventing a measured clock.

The new service tests execute complete Intel/SiS/nForce/AMD/ALi probes for every
ID, every VIA revision, descriptor contents in both directions, capture reopen,
allocation failure, failed stop/restore/release and bounded removal handling.
The callback provider that joins real registry claims, pins, codec rollback
and the IRQ chain to this interface is still required before native selection
can move. Its absence is implementation work in this audio lane, not a graphics
interface dependency or an owner decision. Keep all existing native tests.

## Native provider and lifecycle (continuation round 4)

Implement the real provider against registry resource generations, PMM DMA
runs, memory pins and the existing UC page service. The complete upstream
controller units remain responsible for descriptors, PCM ops and IRQ dispatch.
The provider owns configuration snapshots (including borrowed VIA MC97), all
allocation unwind, stop proof across every physical engine, and readback before
releasing pins or pages. Keep platform state per device. Serialize headless ALSA
calls; IRQ dispatch temporarily selects its own context with interrupts excluded.
A stopped capture stream must detach its runtime before copied-capture pages
can be freed, and reopening must bind the newly pinned payload.

Before any upstream write, retain the established native BAR, firmware-route,
modem and idle-engine proofs. D0/identity and resource generations must be
checked again at enable/master boundaries. A failed posted write, stop, cache
restoration or registry release retains the owner permanently. No blind reset
is a stop proof. Keep the original route and cache sources above; the Linux
v6.12 probe ordering and AC97 quirk implementation define the service behavior.
Unsupported required codec quirks return an error and prevent publication.
Production selection must follow independent provider and backend tests;
compiling or testing a callback mock alone is insufficient evidence.


Round 4 binds the complete controller ops to production primary/auxiliary
selection. Keep the former Intel-family selection priority and the established
`ac97`/`via82xx` owner names. Intel resource layout and the complete firmware
route/modem/idle proof are shared with the historical native transport; VIA
reuses the firmware $PIR proof and rejects active modem siblings. Descriptor
leases use constrained DMA runs, active registry generations, exact live pins
and UC on 440MX; payload/capture retain their existing native pins and leases.
VT8233's documented lack of BME readback is allowed only for that command bit;
every other posted config bit is checked. Snapshot exact config widths and
restore in reverse order, with bus mastering disabled. An idle VIA MC97 can be
borrowed only under an exclusive port claim and matching function identity.

Per-device contexts use the existing `kpages` NORMAL-page service, not the
small heap. Heap allocations made by the controller remain bounded by the
actual kernel heap limit. A global mutex serializes the headless ALSA service
in thread context; IRQ cursor/ack/inhibit paths swap the active context with
IF clear and never acquire that mutex. Short upstream delays use the bounded
kernel `udelay` service, including delays under upstream spin locks. Longer
probe waits use the supplied thread sleep callback.

Physical cursor guards reject absent/unstable/out-of-range CIV/PICB or VIA
index/count/table-pointer observations before using upstream pointer metadata.
Do not report ALSA's last-valid fallback as fresh DMA ownership proof. STOP
uses SUSPEND/TERMINATE, proves inactive status and stable counters, then permits
upstream STOP/reset. Capture close detaches its runtime and descriptor lease
before the native copied-capture pin/pages can be freed. Reopen rebinds the
newly pinned payload and reuses vacant service lease slots. Resume drains the
old IRQ membership, restores/releases the controller context, rebuilds it under
the same BAR/payload leases and pins, reattaches IRQs before silent-DMA START/proof.

fx-irqstall amendment (2026-11-26, `docs/validation/fx-irqstall.md`): for the
intel8x0 family the halt before the stop proof is the glue's
`audioroute_intel_halt`, which writes CR=0 (ALi: the DMACR pause bit, then
CR=0); it is no longer `TRIGGER_SUSPEND`. Upstream SUSPEND also sets
`ichdev->suspended`. `snd_intel8x0_update` then stops writing SR back and
refilling LVI until a `TRIGGER_RESUME` this owner never issues; Linux sends
SUSPEND only for power management, after which it frees the IRQ. The level
INTx then stayed asserted and the ring halted at LVI (image cf258810). VIA
keeps SUSPEND, which is TERMINATE and gates no acknowledgement.

Board tuning follows Linux v6.12 `ac97_codec.c`: native master/headphone binding,
master remapping, AD microphone sharing, Realtek jack detection, EAPD inversion
and EAPD mute LED binding. Every codec write is journalled before posting; saved
register masks account for read-only power/capability bits. Rollback restores
vendor/page-dependent writes in reverse order and power last. A required quirk
with invalid codec identity/capability refuses registration. No optional ALSA
endpoint, public record or firmware licensing claim is added.

IRQ membership is installed after controller preparation and before the first
silent-DMA START, because upstream START enables completion interrupts. The
handler accepts its own source while `proving` and through bounded shutdown;
there is no interval with an enabled DMA source but no native participant.

## Shared rule: the interrupt routing layer's confirmation (fx-vmpolish, 2026-12-17)

Defect: on VMware Workstation the ES1371 was refused with `routing_unqualified`
although the boot record said `[pirq] fn=00:11.0 ... link=62 firmware_line=10
readback=10 route=kept irq=10 reason=ok claim=held`. `audio_pci_routed` looked
for a function whose identity equals the `$PIR` table's "compatible router".
VMware's table names 8086:122e (PIIX); the router at 00:07.0 is 8086:7110
(PIIX4). The PCI IRQ layer had already accepted that machine, so the two
proofs disagreed.

Sources:

- Linux v6.12 [`arch/x86/pci/irq.c`](https://github.com/torvalds/linux/blob/v6.12/arch/x86/pci/irq.c),
  `pirq_try_router` / `pirq_find_router`: the router is the device at the
  table's router address. The table's compatible identity is tried first, then
  the device's own identity. The compatible identity is thus a hint on how
  to program the router, not the identity of a chip that must be present.
  `pcibios_lookup_irq` then reads the link back with the router's `get`.
- Linux v6.12 [`sound/pci/ens1370.c`](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c),
  `snd_ensoniq_create`: the driver enables the PCI device and calls
  `devm_request_irq(&pci->dev, pci->irq, ..., IRQF_SHARED, ...)`. It has no
  router check of its own; the line is the PCI layer's answer.

Decision: `audio_pci_routed` keeps its own conditions (a valid pin, a usable
line, an ELCR that reads back as level for that line) and then accepts the line
when `pci_irq_confirmed()` does (`docs/validation/fx-pirq.md`). Every backend
using the common check has the same rule: ES137x and the other transports of
`audio/backend.c`, YMF7xx, Crystal, the ESS/Solo-1 family (`audiomore`) and
AC'97 (`ac97.c` and `audioroute`).
`ac97.c` keeps Intel's fixed chipset routes first, and now also asks the
common check when they do not apply: VirtualBox puts an 82801AA (8086:2415) at
00:05.0 behind a PIIX3 (8086:7000), where no ICH LPC bridge exists and the
audioroute probe failed.

Not relaxed: the exact-identity fallback in `audio_pir_route`. It serves a QEMU
machine without a table and south bridges outside Linux's router list, where
nothing else confirms the line. Relaxing it there would accept an unknown
router. Still refused: a router that reads another line or an unrouted link, a
function without a table entry, a line held only by a guess or by the firmware,
a conflict, an edge-triggered or floating ELCR. A device that does not answer
fails later in the backend's own bounded codec/DMA proof, unchanged. No check
shows that a device really raises its shared line before the stream
starts; the DMA proof and the polling service cover a silent line, unchanged.

Limits that give way (fx-vmpolish round 2). A line the routing layer
confirms is accepted without three conditions the audio decoders applied before
(`audio_pir_route`, `audio_pci.c`):

- the line being a member of the link's bitmap in the `$PIR` entry (the
  generic `audio_le16(table + at + 1)` test, old `audio_pci.c` line 44);
- SiS 85C503 links limited to the INTA-D registers 41h-44h (on-chip links were
  refused as having revision-specific layouts);
- VIA links limited to 1-4 (so PIRQ E and above, and on-chip links, were refused).

These are Linux v6.12 behaviour, so the audio drivers no longer demand more of
a route than the PCI layer that gives them their interrupt:
`pcibios_lookup_irq` in [`arch/x86/pci/irq.c`](https://github.com/torvalds/linux/blob/v6.12/arch/x86/pci/irq.c)
masks the bitmap with `pcibios_irq_mask` and, when the device's line is not in
it, only warns ("IRQ %d doesn't match PIRQ mask %#x; try pci=usepirqmask") unless
`pci=usepirqmask` (`PCI_USE_PIRQ_MASK`) was given; `pirq_sis503_get` reads the
register the link number names (a link of 1-4 maps to 41h-44h, any other value
is the register itself) and returns zero only if the disable bit is set;
`pirq_via_get` / `pirq_via586_get` read the nibble of register 55h for the
link, with no range check of their own. The kernel's router layer
(`core/pci_irq.c`, a port of those functions) is the one place that decodes
links now; its read-back must equal the function's line
(`pci_irq_confirmed`), which is the stricter of the two tests where it matters:
a link read as disabled or as another IRQ is refused, while a bitmap that omits
the line, which Linux ignores, no longer refuses. The dropped conditions still
apply to the exact-identity fallback in `audio_pir_route`, which runs only when
the routing layer does not confirm (no table, an unknown router).

Host tests: `tests/host/pci_irq_test.c` `test_audio_route` (the VMware and
VirtualBox records on the production routing layer and production
`audio_pci.c`, plus the other router models) and
`tests/host/audio/second_set_test.inc` (`test_audio_routes`, and
`test_ac97_slot_route` for the VirtualBox AC'97 through `ac97_platform_admit` and
`ac97_init`, with the routing layer's read-back confirming and disagreeing).
