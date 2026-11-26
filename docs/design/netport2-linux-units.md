# Remaining baseline network units

The fx-netport2 directive selects complete Linux v6.12 translation units.
The v6.12 tree still contains 3c509, 3c515 and ISA ne; no older release is
necessary for those units.

Primary sources inspected:

- [b44 and its SSB dependency](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/broadcom/b44.c)
- [skge](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/marvell/skge.c)
- [sky2](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/marvell/sky2.c)
- [via-velocity](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/via/via-velocity.c)
- [natsemi](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/natsemi/natsemi.c)
- [8139cp](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/8139cp.c)
- [epic100](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/smsc/epic100.c)
- [3c509](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/3com/3c509.c)
- [3c515](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/3com/3c515.c)
- [ISA ne](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/8390/ne.c)
- [8390 core](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/8390/lib8390.c)
- [PCI identity constants](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h)

Repository comparison: the existing private netlinux adapter admits only
sis900, forcedeth and early r8169. Its fixed arena and explicit port
operations require per-family DMA validation, stop proofs and interrupt
semantics. Adding a PCI identifier alone cannot establish driver support.

Implementation decisions: keep immutable complete donors separate from
private CiukiOS glue; use the existing resource owner and bounded service
dispatcher. Preserve each Linux handler's acknowledgement semantics.
Advertise a family in the hardware ledger only after its production adapter
and chip-model tests exist. No public ABI change is required merely to add a
private netif driver. Firmware, if required, uses the existing firmware
service. No new panic paths are permitted.

The PCI wrappers are 8139cp, natsemi, epic100, via-velocity, b44, skge
and sky2. The ISA/PnP wrappers are 3c509, 3c515 and ne_isa (ne/lib8390);
their ownership and evidence are described below.
Each executes the complete generated upstream unit, retains the native
seven-page DMA claim, validates descriptor ownership and bus addresses, and
proves stop before freeing resources. Linux callbacks see the requested
interrupt mask while the native worker keeps the physical source masked.
The C-mode RTL8139 matcher covers revisions 00-1f; C+ covers 20-ff, matching
the original C+ probe rejection rule. Private netdev storage now provides
64-byte alignment for the C+ record without increasing the allocation cap.

All three ISA families now join the existing PnP enumerator to the native
netif resource owner, with model evidence and implemented ledger rows.
Existing beyond-baseline forcedeth/r8169 rows remain absent; no additional
pre-existing baseline network family without a driver was found in the ledger.

## Round 2: BCM4401 PCI SSB services

Research checked on 2026-11-26 against Linux v6.12
[SSB PCI access and SPROM](https://github.com/torvalds/linux/blob/v6.12/drivers/ssb/pci.c),
[core reset and DMA translation](https://github.com/torvalds/linux/blob/v6.12/drivers/ssb/main.c),
[bus enumeration](https://github.com/torvalds/linux/blob/v6.12/drivers/ssb/scan.c) and
[register definitions](https://github.com/torvalds/linux/blob/v6.12/include/linux/ssb/ssb_regs.h).
The native owner admits only BCM4401 PCI Ethernet, whose backplane has three
cores. Core switching is serialized by the device owner; each temporary PCI
core transaction restores the Ethernet window before returning, including
failure paths. The top half consequently never switches a window. Unknown
cores, unsupported SPROM layouts, invalid CRC/MAC and reset timeouts fail
closed; no synthetic MAC or PHY is supplied.

The two original 4096-byte descriptor tables retain their hardware alignment
and 512-entry wrap; pending queues become four RX and three TX entries.
The existing seven-page allocation is partitioned into three descriptor/filter
pages and four frame pages, with eight SKBs. This does not raise a memory
limit or a physical allocation: it trades queue depth for fixed aligned tables.
A measured target-memory audit remains required after compiling the unit.

PCI core initialization enables the bridge, fixes its SPROM shadow core index,
and disables old routing before the b44 probe. Routing covers both the old
backplane vector and revision-6 PCI IRQ-mask path. PCI prefetch/burst,
pre-revision-5 timeout/broadcast and revision-11 MRM settings follow
[Linux PCI-core services](https://android.googlesource.com/kernel/common/+/refs/heads/android16-6.12-2025-12/drivers/ssb/driver_pcicore.c).
The v6.12 raw PCI-core URL was unavailable to the research tool; the kernel's
6.12 branch and Torvalds source snapshots were consulted for these functions.
The three IDs are 14e4:4401, 4402 and 170c, as in the pinned v6.12 PCI ID
header already present in third_party/linux-audiomore/upstream/include/linux/pci_ids.h.
The former absent-ledger 170d entry was incorrect and is removed.

The complete upstream unit passes independent chip models for both core
revision classes, internal/external C22 PHY, short/full-size frames, 512-entry
wrap, full TX queue, W1C IRQs, link change, malformed receives, stop/reprobe
and final release. Fault cases retain resources for invalid descriptors,
stuck engines, missing hardware, MDIO exhaustion and invalid RX producer.
Bad ROM CRC/revision/MAC, a missing PCI core, failed window switching and
absent PHY are rejected. b44's two aligned rings and all frame buffers stay
inside the original seven pages; no memory ceiling was increased.

For skge/sky2 shared ownership, the private services now support an explicit
two-netdevice limit per physical owner (default remains one). MACs, names,
registration bits and NAPI records stay independent. Aggregate registration
stays live until the last netdevice unregisters. Serialized tasklet services
coalesce duplicate scheduling, defer self-rearm to another dispatcher pass,
and cancel embedded registrations before their containing allocation is freed.
These services have host regressions; they do not by themselves register or
qualify either Marvell family. Native multi-port publication, per-port frame
routing and complete Marvell unit adapters/models were completed in Round 3.

The admission/after-stop idle proof temporarily selects core zero under IRQ
exclusion and restores the firmware window with bounded config readback. It
never resets the chip. Native lifecycle tests also start with the firmware
window selecting the PCI core, proving attach and repeated resume while
preserving that original selection at final release.

## Round 3: Marvell ownership

Research on 2026-11-26 compared the pinned complete skge/skge.h units with
the [v6.12 driver](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/marvell/skge.c),
[Linux NAPI contract](https://docs.kernel.org/networking/napi.html) and
[DMA ownership guide](https://docs.kernel.org/core-api/dma-api-howto.html).
The existing single-netdevice native adapter cannot safely publish two ports
by duplicating a PCI claim. The physical netif must keep the sole DMA/IRQ
claim; a second copied-frame endpoint uses that owner's mutex and lifetime.
Each Linux netdevice retains its own MAC, stats, filter, queues and NAPI.
The seven-page arena and existing allocation caps remain unchanged. Reduced
rings trade queue depth for bounded memory. Linear frames disable offloads.

Skge's B0_SP_ISRC read masks IRQs; it is not W1C. A native top half records
the cause and masks B0_IMSK; the serialized donor handler consumes the replay
and acknowledges each queue/PHY source through its original registers.
DMA engines must be stopped and their supervisor idle bits observed before
the donor frees either port's ring. A timeout quarantines the physical owner
and retains both ports' storage. Genesis is excluded by the donor's existing
CONFIG_SKGE_GENESIS selection; this port targets Yukon/Yukon-Lite/Yukon-LP.

The regression suite exposed the upstream v6.12 overlap for D-Link 1186:4302.
The generated skge table removes that ID, following upstream commit
[d01103fdcb871fd83fd06ef5803d576507c6a801](https://cos.googlesource.com/third_party/kernel/+/f73c042724d95caab95b196b8603574ae32b825a).
It belongs to r8169; the immutable donor is retained unchanged.

Sky2 research uses the pinned v6.12 source and the kernel-maintainer
[sky2 source mirror](https://linux.googlesource.com/linux/kernel/git/dhowells/linux-fs/+/refs/heads/afs-dns/drivers/net/ethernet/marvell/sky2.c)
for the shared status ring and prefetch-unit protocol; direct web retrieval
of the v6.12 sky2 URL failed. The local v6.12 pin controls all generated code.
Each published status producer/cursor and completion window requires bounds
checks before dereference. RX errors consume NAPI budget. One producer
snapshot per poll bounds a pass even under sustained metadata interrupts.
The existing native timeout/fault owner retains both ports' DMA; the donor's
independent whole-device restart callback cannot bypass that owner.

Round 3 host evidence covers skge Yukon/Yukon-Lite/Yukon-LP and sky2
Yukon-XL/EC/EX, with dual-port copied-frame separation, original IRQ
acknowledgement, power stop/reprobe, filters and final release. Fault models
retain resources for invalid descriptors/status/completions, missing hardware,
stuck engines, MDIO exhaustion and shared TX timeouts. A not-yet-owned status
is bounded to one poll snapshot. Invalid I/O BARs reject before MMIO access.
Other sky2 chip variants lack separate models. The ISA work that remained
at the end of Round 3 is implemented in the following section.

The production-flag audit links 125 translation units. Its measured network
proof is 3,719,168 / 4,194,304 bytes, including 70 derived private-owner pages
(68 previously, before context growth and allocator rounding). The seven-page
DMA claim, 64 KiB private-allocation cap and network ceiling are unchanged.
Shared filters consume a 512-byte reserve in the existing descriptor page.
LeakSanitizer/H1 reruns and integration remain lead gates; no image build or
hardware evidence is claimed by these host results.

## ISA PnP ownership and complete donor integration

All ten requested families now have complete donor translation units in the
canonical netlinux source recipe. `ne_isa.c` includes the complete `lib8390.c`
and `ne.c` together and namespaces delayed 8390 exports; production `nm`
checks cover this combination and the other linked network libraries.

Primary sources compared with the repository before integration:

- [Linux v6.12 3c509](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/3com/3c509.c)
  and [3Com EtherLink III technical reference, diagnostic registers, pp. 6-28/29](https://www.ardent-tool.com/NIC/3c5x9b_Technical_Reference.pdf).
  The stop predicate tests TX/RX enabled and TX transmitting bits 11/10/9;
  bits 15/14 are loopback controls and cannot prove stop.
- [Linux v6.12 ne](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/8390/ne.c)
  and [lib8390](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/8390/lib8390.c).
  Preserve generic packet-ring handling and PIO transfers into card RAM,
  leaving acknowledgement to the original handler. A native top half must
  not switch register pages while the worker owns them.
- [Linux v6.12 x86 DMA services](https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/include/asm/dma.h)
  and [upstream 3c515 source mirror](https://android.googlesource.com/kernel/msm/+/2d94dfc8c38edf63e91e48fd55c3a8822b6a9ced/drivers/net/3c515.c).
  Corkscrew supports PIO and bus-master paths with a cascade DMA channel. Match mask/mode operations
  for channels 5-7; do not cast virtual addresses to bus addresses. The exact
  v6.12 donor remains the immutable file verified by UPSTREAM.json. Direct
  web retrieval of v6.12 3c515 was unavailable; the older upstream mirror
  corroborates the cascade/FIFO architecture, not the pin's byte identity.
- [The original driver's 3c515 installation notes](https://webhome.phy.duke.edu/~rgb/brahma/Resources/beowulf/linux/drivers/3c515.html)
  describe TCM5051 using one configurable I/O base, one IRQ and one DMA
  channel. Indexed source excerpts were readable; direct retrieval failed.
  Together with the pinned donor's port-0 accesses, this supports selecting
  one PnP I/O option and separately leasing its fixed decoded aliases.
  Unrecognized multiple-I/O layouts remain rejected rather than rewritten.
- [ISA PnP upstream configuration service](https://android.googlesource.com/kernel/msm/+/10b275ddfd05ccb414cfe0cc56a0f47ff20fe807/drivers/pnp/isapnp/core.c)
  and the already imported v6.12 enumerator in audiomore/isapnp.c. Reuse that
  inventory and its configuration mutex; never run a second serial-isolation
  pass over active audio devices. Original v6.12 source links and hashes are
  retained in the audio package. The web v6.12 endpoint was unavailable.

The existing PCI attach path cannot own an ISA function: it validates BARs,
reads PCI configuration and enables bus mastering. `netif_attach_isa` instead
claims the primary port, exclusive edge IRQ and existing seven-page native
arena before activation. It shares the ordinary network queue, worker, stats,
IRQ chain, power stop/reprobe and fault owner. It makes no fictitious PCI ID
or BAR. Physical ISA interfaces receive slots before optional sibling ports.

The kernel-private inventory interface is in `ciuki/isapnp_inventory.h`;
its implementation keeps the existing `audiomore_` symbol namespace. Selection
checks complete dependent option sets, resource registry conflicts and active
PnP logical devices. Clients with no host-memory DMA may select one cascade
channel for Corkscrew. Activation requires the actual port/IRQ/DMA leases,
revalidates the tuple against the options, saves configuration, verifies writes
and retains a failed transaction. Stop is proved while decoding is live;
restoring firmware's inactive configuration can remove the aperture. Subsequent
lease release uses that latched proof. This is modeled explicitly.

3c509 admits its seven upstream PnP logical IDs and uses the upstream FIFO,
EEPROM, media and interrupt paths. 3c515 admits TCM5051 with capability 0x11c7,
leases both decoded aliases and a cascade channel, and uses the complete
PIO, fragment-DMA or descriptor-DMA path selected by the donor's capability
and private board-option bits. RX/TX counts are 8/4. Descriptor arrays reside
in borrowed coherent storage; SKB slots use checked arena mappings. No CPU
pointer is cast to a bus address.
NE2000 admits AXE2011/EDI0216/PNP80d6 and uses the complete generic ring/core.
No broad ISA contention, EISA or NE port scan is invoked. 3c515 prefers the
existing 24-bit allocator for the same seven-page arena. If the low zone is
unavailable, the ordinary allocator and PIO are selected at runtime. No
memory limit or pool size increases and no build variant is introduced.

PIO donors consume an SKB immediately after upload, before wire completion.
The native watchdog therefore tracks submitted and observed completed frames
independently of SKB ownership. It faults on a completion deadline instead of
losing timeout coverage when the SKB is consumed. Faulted resources remain
pinned; 3c515 also masks its leased cascade channel. Model tests cover invalid
RX sizes/pages, stuck discard/reset/remote DMA/engines, missing hardware,
unsupported capability and DMA-channel admission, IRQ masking/acknowledgement,
filters, FIFO/ring wrap and two power cycles. Production enumeration glue is
exercised with every admitted PnP ID; the shared enumerator itself is tested
with audio, all three network tuples, checksums, lease rejection and rollback.

Expanded NatSemi external-PHY/Aculab and SMSC 83c175/no-MII models exercise
previously uncovered donor paths. NatSemi's preamble shift and two PHY-ID high
word shifts require unsigned operands for defined C behavior; these are exact
preparation patches, with UBSan evidence. An ignored or absent PHY deliberately
has unknown link state rather than a fabricated link reading. NE2000 also
reports unknown link state, consistent with the existing native 8390 driver.
The additional variants' donor logic remains in the complete imported units.

The [Intel 8237A datasheet, figure 6 and programming notes](https://www.pcjs.org/documents/datasheets/intel/INTEL_8237A_DMA.pdf)
marks reads of mask/mode control addresses illegal. The cascade adapter never
reads those controls or the read-clear shared TC status. It masks only its
leased channel, programs cascade mode, then honors the donor enable request.
The donor's adjacent enable/mode calls are serialized this way so mode is
written while masked, as the Intel programming rule requires. Stop writes a
channel mask and proves the NIC engines idle; it does not claim a mask
readback. The register model rejects illegal/shared-status reads and asserts
that every mode write occurs while the selected channel is masked.

3c515 bus-master models cover the donor's fragment and descriptor branches,
short-frame copying, long-frame zero-copy/refill, repeated ring wrap, a fully
completed ring with temporary SKB pressure, late TX-cursor changes, malformed
DMA addresses/lengths, pending fragment stop, and a writer that refuses stall.
Both DMA interfaces must stop before the original close/remove frees their
storage. A late bad cursor unlocks and faults before donor retirement changes.
Legacy mappings transfer to CPU ownership before the core's SKB put/submit/free
operations, retaining the core's existing rule that a queued buffer cannot be
DMA-owned. Every map is confined to the owned arena below 16 MiB. A model with
no low DMA run exercises NORMAL-memory PIO fallback; it is not a second image.
Only 0x11c7 and that capability word plus its donor bus-master bit are admitted.
The source recipe preserves every complete donor and checks each generated edit.
