# Early nForce Ethernet platform contract

Research and implementation contract, 2026-11-25. Directive: fx-netforcedeth.

The baseline's MCP/nForce and nForce2 integrated Ethernet functions are
NVIDIA `10de:01c3` and `10de:0066`, PCI Ethernet class `02:00`. These are the
first two entries of [Linux v6.12 forcedeth.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/nvidia/forcedeth.c).
Directive `fx-netfix` extends admission to all eleven entries through MCP04
in that exact upstream table: 01c3, 0066, 00d6, 0086, 008c, 00e6, 00df,
0056, 0057, 0037 and 0038. The first three use descriptor v1; the next four
use v2; CK804/MCP04 use v3, including zero high DMA addresses on i686.
MCP51 and later retain absent ledger entries. Their power/management/MSI
sequences are not guessed. These changes supersede the two-ID restrictions
below and in the original port notice.

The implementation comparison uses Linux **v6.12**, forcedeth 0.64,
`nv_probe`, `nv_open`, `setup_hw_rings`, `nv_txrx_reset`, `nv_tx_done`,
`nv_rx_process`, their optimized counterparts and `nv_update_stats`.
Before any PHY transaction, mask MIIMask, clear only AdapterControl.RUNNING,
then acknowledge MIIStatus, in `nv_probe` order. Preserve descriptor selection
in every reset/setup/kick, per-format last/error/length bits and watermark,
legacy backoff and clear-on-read V1 statistics. Four copied TX slots stay
below upstream's CK804/MCP04 limit of sixteen packets in hardware, so the
ownership deferral used for larger upstream rings cannot trigger here.
Checksum/TSO/VLAN acceleration stays disabled at the copied-frame seam;
the descriptor-v2/v3 receive checksum metadata is not trusted by the stack.

The upstream file is retained intact with its license, source hash and a
source-only archive under `third_party/linux-forcedeth/`. The platform adapter
documents every adaptation in `PATCHES.md`. Preserve the upstream MAC, PHY,
initialization, descriptor-v1/v2/v3, receive-error, link, multicast, timer cleanup
and stop/reset sequences. Linux's skb/NAPI/ethtool/PCI wrappers become the
existing copied-packet netif, registry, PMM, INTx and worker services. No Linux
network stack, second PCI scanner, or new public ABI is introduced.

The fx-netfix Round 4 provenance audit restores exact upstream v6.12 source
and license bytes: the earlier snapshot omitted blank lines. All nonblank
lines are unchanged. Their Git blob IDs, SHA-256 values and regenerated
deterministic source archive are checked by the host source oracle. The
pre-scan shutdown is at upstream lines 6016–6024 (the directive's earlier
5654–5662 range referred to the normalized snapshot). Runtime adaptation
and scope stay the same.

The hardware declaration oracle also compares the adapter's complete copied
declaration range (`TX_WORK_PER_LOOP` through `NV_RESTART_RX`) against that
independently pinned [v6.12 donor](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/nvidia/forcedeth.c#L55-L585).
The register model includes the production header, so successful model traffic
alone cannot detect a shared wrong register or descriptor bit. Only comments,
whitespace, `__le32` to `uint32_t`, and unsigned one-bit shifts are normalized;
register offsets, macro expressions, descriptor members and PHY constants
must otherwise match. This is source-fidelity evidence, not a claim to compile
the full Linux translation unit or qualify physical hardware.

The admission oracle additionally compiles the production `nf_match` and
`nf_capabilities` functions, using capability values from the independently
pinned donor. It checks all 65,536 PCI device IDs against the eleven contracted
upstream records, including every capability bit and refusal of later IDs.
For each admitted identity it checks every vendor and every class/subclass
pair, so an alias cannot bypass the NVIDIA Ethernet-class restriction.
This complements the per-family bring-up, traffic, interrupt and power models;
it does not establish original Linux translation-unit build coverage.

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
per pass. Keep the upstream timer interrupt for the first seven IDs, whose
capabilities include DEV_NEED_TIMERIRQ. CK804/MCP04 instead have
DEV_HAS_STATISTICS_V1: sample all 21 clear-on-read counters once per second
and on stop, discard the initial/resume baseline, and merge hardware and
descriptor errors without counting the same error twice. The other seven
IDs use software counters only. All public totals use common netif statistics.
Receive multicast uses the upstream all-multicast filter because netif has
no subscription-list API;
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
ordering, all eleven IDs and three descriptor formats, MAC orders, PHY
operations/vendor recipes, autonegotiation, traffic both ways, ring wrap/full,
missing interrupts, error classes, link
down/up, multicast/promiscuity, suspend/resume, deadlines and retained storage
on failed stop. Run `tests/host/net/run.sh` with ASan/UBSan and compile changed
kernel translation units with production i686 flags. The lead reruns LSan
outside the sandbox. No QEMU or image build in this lane. Stock QEMU supplies
no forcedeth model; real nForce/MCP and nForce2 boards must establish DMA,
cable/link changes, sustained traffic, interrupts, PHY identity, reset and
power restoration before hardware qualification can be claimed.

Round 2 source audit: retain the complete RX-pause resolution table from
`nv_update_linkspeed` (Linux v6.12, RX pause branch), even when PHY readback
differs from the default CAP+ASYM advertisement. CAP alone requires peer
CAP; CAP+ASYM also permits peer ASYM alone. Neither no-pause nor ASYM-only
local advertisement enables RX pause. Half-duplex and incomplete negotiation
disable it. Exercise all sixteen advertisement pairs and live changes with
unchanged speed/duplex. After observing descriptor ownership returned to the
CPU, apply the existing coherent-DMA compiler barrier before payload access;
this complements the publication barrier required by the DMA API guide.
Suspend tests must include outstanding TX and unconsumed RX descriptors,
then prove those frames are not replayed after rings are rebuilt on resume.
