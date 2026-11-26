# Early nForce/MCP and nForce2 Ethernet

Date: 2026-11-25. Contract: [forcedeth-contract.md](../design/forcedeth-contract.md).
Directive: `fx-netforcedeth`. Host evidence applies to this source change;
there is no built image or image SHA-256 in this lane.

Research used the pinned [Linux v6.12 forcedeth driver](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/ethernet/nvidia/forcedeth.c),
its [MII definitions](https://raw.githubusercontent.com/torvalds/linux/v6.12/include/uapi/linux/mii.h)
and the [DMA API guide](https://docs.kernel.org/6.12/core-api/dma-api-howto.html).
The upstream early entries are `10de:01c3` and `10de:0066`, descriptor v1,
with timer IRQ and link polling required, and without hardware-statistics,
MSI, high-DMA, checksum, VLAN or TX-pause capabilities. The source file hash
is `ba369657e1a2b6a5b2986ac35edd042dacffd0afb3fc197b50e005b93e19b645`.
The original file, source-only archive, license and adaptation ledger are in
`third_party/linux-forcedeth/`. The archive is not a full Linux distribution.

Repository comparison: existing NICs already use claims before MMIO, pinned
DMA, bus-master admission after ring preparation, copied queues, bounded INTx
work, thread polling and retained quarantine. Those services are reused.
The Windows 98 Resource Kit's chapter 29, section "Architecture for the
Network Driver Interface Specification" (`wrkc29_4.htm`, owner-provided
read-only research tree) describes shared wrapper services and device-specific
miniport work. This supports retaining the existing common platform/device
separation; it does not turn this native driver into a Windows binary driver.

The independent model in `tests/host/net/forcedeth_test.inc` runs the production
attachment, netif callbacks and power paths. It checks literal 8-byte hardware
descriptor addresses and lengths, register W1C behavior, DMA preparation before
mastering, short-frame padding and packet content, both supported IDs, both
firmware MAC orders, invalid MAC refusal, PHY scanning at 0/1/31, double-read
carrier, autonegotiation, four 10/100 modes and conditional RGMII Gigabit.
Ordered write traces cover Cicada, Vitesse, RTL8211B, RTL8211C, RTL8201,
Realtek's zero-ID1 variant and the Marvell E3016 erratum. The default disabled
crossover path is restored on stop.

Runtime cases cover RX/TX wrap, full rings, RX_NOBUF recovery, lost/shared
interrupts, masked IRQ deferral, fallback without IRQ ownership, multicast,
promiscuity including link-down changes, link loss/restoration, normal TX
errors, zero-retry reseed, RX hard/soft/ERROR4 errors, bad pointers/lengths,
MMIO loss, MII/reset/setup/delay deadlines, inherited PHY power-down and warm
reboot recovery. Two retained-resource suspend/resume cycles lose MAC registers
and then exchange packets. Failed suspend and failed resume retain uncertain
DMA and mappings, as do fatal runtime/stop failures.

Validation commands and results, including precise lead reruns, are in
`build/codex/netforcedeth-report.md` (also copied to the directive's requested
`fx-netforcedeth-report.md`). The network model, device catalogue and real lwIP
host suites use ASan/UBSan with the explicitly authorized sandbox setting
`ASAN_OPTIONS=detect_leaks=0`; this is not LSan evidence. The ABI check uses the
actual i686 target layout and native fixed-width oracle, because the sandbox
rejects its 32-bit runtime probe with SIGSYS. No public ABI/SDK record or
constant changed; the only net.h declaration adds the internal driver symbol.

The target stack compiles and relocatably links 97 production i686 units,
including forcedeth; its FPU/SIMD and network memory-ceiling checks pass.
The executed IRQ cost replay passes all nine NIC handlers: forcedeth's
38 samples reach 11 microseconds against its 50-microsecond model budget;
the common wrapper reaches 14 microseconds. These are the repository's
explicit instrumentation cost model, not physical-board timing measurements.
The API reference generator produces no content change. A full canonical
image build, lead integration/review and outside-sandbox LSan/H1 reruns
are outside this implementer's sandbox task.

Hardware qualification remains open for each real MCP/nForce and nForce2
board. Collect controller/revision/subsystem IDs, PHY IDs and firmware MAC,
DHCP/ARP and sustained bidirectional TCP/UDP traffic, simultaneous RX/TX and
ring wrap, actual/shared interrupt activity, cable loss/reconnect and media
renegotiation, multicast, cold/warm reset and suspend/resume. Preserve tester
serial/disk logs with the lead's image SHA-256. Stock QEMU has no forcedeth
device; no QEMU or physical-board evidence is claimed by these host tests.

## Round 2 source audit

The comparison with Linux v6.12 `nv_update_linkspeed`, lines 3346–3371,
found that the initial port's short RX-pause expression accepted a CAP-only
local advertisement paired with an ASYM-only peer. Upstream requires local
CAP+ASYM for that peer. The port now follows the full RX-pause table, while
retaining the early controllers' lack of TX-pause support. The host model
exercises all sixteen advertisement pairs with speed/duplex unchanged, then
half-duplex, incomplete negotiation and renegotiation. The normal default
CAP+ASYM advertisement behaves as before.

The coherent-DMA barrier now also separates the RX ownership observation
from payload reads, following the DMA API's ordering requirement; the i686
platform continues to use its existing coherent identity mapping. Suspend
coverage now leaves an uncompleted TX and an unconsumed RX descriptor in
each of two cycles. It checks failed completion accounting, retained storage,
cleared TX occupancy and absence of old frames after resume, then exchanges
new packets in both directions. The sanitizer network run passes 2,197,284
checks. The production target check still passes all 97 translation units,
relocatable linkage, FPU/SIMD audit and the 3,121,152-byte network ceiling.
The original upstream file and hashes are unchanged; the adaptation ledger
records these refinements. Exact commands and refreshed evidence are in the
report's Round 2 section. No public ABI or SDK header changes are needed.
