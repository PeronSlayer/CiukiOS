# Early nForce Ethernet platform contract

Research and implementation contract, 2026-11-25. Directive: fx-netforcedeth.

The baseline's MCP/nForce and nForce2 integrated Ethernet functions are
NVIDIA `10de:01c3` and `10de:0066`, PCI Ethernet class `02:00`. These are the
first two entries of [Linux v6.12 forcedeth.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/nvidia/forcedeth.c).
Later nForce3/MCP/PCIe IDs are excluded: their descriptor, offload, power,
management-unit and interrupt capabilities differ. This is the complete base
transport for these two early IDs, not admission of all NVIDIA Ethernet.

The upstream file is retained intact with its license, source hash and a
source-only archive under `third_party/linux-forcedeth/`. The platform adapter
documents every adaptation in `PATCHES.md`. Preserve the upstream MAC, PHY,
initialization, descriptor-v1, receive-error, link, multicast, timer cleanup
and stop/reset sequences. Linux's skb/NAPI/ethtool/PCI wrappers become the
existing copied-packet netif, registry, PMM, INTx and worker services. No Linux
network stack, second PCI scanner, or new public ABI is introduced.

BAR0 is a 32-bit memory BAR; use a claimed uncached 4 KiB mapping. Registers
through PowerState (0x26c) implement the early MAC; preserve upstream's
PHY-specific PowerState2 (0x600) reset only for RTL8211C. Refuse firmware-active
engines before any device writes. Initialize with bus mastering disabled;
publish RX/TX descriptor addresses before enabling mastering. Early devices
use contiguous 8-byte descriptors, unlike the common 16-byte helper stride.
Eight RX and four TX slots reuse the existing seven-page pinned DMA arena;
private PHY state uses its spare metadata area. Packet buffers are 2 KiB,
RX advertised size 1564, and the network API retains its 1514-byte frame cap.
TX is copied/padded to 60 bytes and uses length minus one; RX excludes FCS.

[Linux DMA API guidance](https://docs.kernel.org/6.12/core-api/dma-api-howto.html)
requires descriptor contents to precede ownership publication even for
coherent memory. The existing i686 coherent, identity bus-address platform
and compiler DMA barrier apply here; no IOMMU or noncoherent architecture is
claimed. CPU pointers are never written into device descriptors.

Read the firmware-loaded MAC registers, observing TransmitPoll's byte-order
workaround bit; there is no forcedeth EEPROM-command interface. Reject invalid
MACs rather than inventing an address. Retain the valid station address across
suspend even if hardware loses the workaround bit. Restore reversed firmware
MAC order on proven stop. Scan PHY addresses 1..31,0; retain upstream vendor
recipes and restart autonegotiation. Link requires current (double-read) BMSR
carrier and completed negotiation; synchronize MAC speed/duplex/pause with the
PHY, stopping engines before changing media. Link events also request an
immediate worker update; the common deadline provides backup link polling.

Interrupts only read, mask, acknowledge and publish bounded cause bits. The
thread poller retires TX even without an interrupt and services one RX frame
per pass. Keep the upstream timer interrupt for early chips with missing TX
interrupts. Counter updates use the common netif statistics; these IDs have
no upstream hardware-statistics capability. Receive multicast uses the
upstream all-multicast filter because netif has no subscription-list API;
unicast remains station-address filtered. Promiscuous transitions preserve
DMA/rings and stop only RX. No new public multicast API is needed.

Bound every wait by elapsed time and iteration count. Fatal MMIO, malformed
DMA pointers, unproved stop/reset, MII timeout and TX deadline failures return
errors to common quarantine, which masks sources, disables mastering and
retains uncertain DMA/mappings/claims. No new panic path. Reset never makes
an unproved busy engine's storage reusable. Resume goes through the existing
stop/PCI-command/init/start lifecycle with PHY and filters restored, without
reallocating live storage. Wake-on-LAN and Linux administrative diagnostic
interfaces are not exposed by this netif seam.

Host evidence must exercise production attachment, claims, MMIO and PCI/DMA
ordering, both IDs, MAC orders, PHY operations/vendor recipes, autonegotiation,
traffic both ways, ring wrap/full, missing interrupts, error classes, link
down/up, multicast/promiscuity, suspend/resume, deadlines and retained storage
on failed stop. Run `tests/host/net/run.sh` with ASan/UBSan and compile changed
kernel translation units with production i686 flags. The lead reruns LSan
outside the sandbox. No QEMU or image build in this lane. Stock QEMU supplies
no forcedeth model; real nForce/MCP and nForce2 boards must establish DMA,
cable/link changes, sustained traffic, interrupts, PHY identity, reset and
power restoration before hardware qualification can be claimed.

Round 2 source audit: retain the complete RX-pause resolution table from
`nv_update_linkspeed` (Linux v6.12 lines 3346–3371), even when PHY readback
differs from the default CAP+ASYM advertisement. CAP alone requires peer
CAP; CAP+ASYM also permits peer ASYM alone. Neither no-pause nor ASYM-only
local advertisement enables RX pause. Half-duplex and incomplete negotiation
disable it. Exercise all sixteen advertisement pairs and live changes with
unchanged speed/duplex. After observing descriptor ownership returned to the
CPU, apply the existing coherent-DMA compiler barrier before payload access;
this complements the publication barrier required by the DMA API guide.
Suspend tests must include outstanding TX and unconsumed RX descriptors,
then prove those frames are not replayed after rings are rebuilt on resume.
