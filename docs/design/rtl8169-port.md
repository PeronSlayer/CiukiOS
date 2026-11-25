# RTL8169/8110 PCI and first RTL8168 PCIe port

## fx-netfix continuation: first PCIe MAC

The upstream author's [MAC 11 detection removal](https://lists.openwall.net/netdev/2024/05/27/213)
identifies XID `300` (mask `7c8`) as the first PCIe chip version. Its removal
was a maintenance decision about rare hardware, not a replacement programming
sequence. Restore that exact match for the beta's older-machine coverage;
Linux v6.12 still contains its firmware-free `rtl8168bb_hw_phy_config`,
`rtl_hw_start_8168b`, tally and RX FIFO overflow recovery paths. Do not map
another XID to it. The original RTL8111's 2004 datasheet does not itself
establish an XID: coverage of that named part remains unqualified.

Implement the MAC 11 base Ethernet path on the existing BAR0 port-I/O and
netif lifecycle. Follow the v6.12 PHY page-1 register-16/22 sequence, skip
PCI-only latency/PLL/magic programming, clear Config3.Beacon, use the PCIe
CPlusCmd/MaxTxPacketSize start, and reset in worker context on RX FIFO
overflow. Retain the existing bounded recovery/quarantine policy. No firmware
file is named by its chip entry. LED class registration is optional Linux
control glue; preserve board LED programming without adding a userspace API.

PCIe configuration follows [Linux PCI access](https://github.com/torvalds/linux/blob/v6.12/drivers/pci/access.c)
and [ASPM link programming](https://github.com/torvalds/linux/blob/v6.12/drivers/pci/pcie/aspm.c):
bounded capability traversal, correctly sized configuration writes and
readback. Disable endpoint L1 before PHY access (an endpoint that disallows
L1 prevents this link entering L1); leave upstream-port ownership with the
bus manager. Use 4096-byte maximum read requests as `rtl_jumbo_config` does
for MAC 11 at MTU 1500, and disable inherited PCI MSI before shared INTx.
Replay these checks on resume. Missing/malformed capabilities, inaccessible
configuration and unacknowledged writes refuse admission through existing
errors. This endpoint-only policy is platform glue, not a full Linux ASPM
manager or permission to write another device's PCI configuration.

MAC 01's original path is separately sourced from
[Linux v2.6.20-rc7 r8169.c, blob 577babd4c9386559001b725e030f9b56b878a894](https://linux.googlesource.com/linux/kernel/git/torvalds/linux/+/refs/tags/v2.6.20-rc7/drivers/net/r8169.c).
Its PHY configuration returns without an S/SB/SC vendor batch; its start
sets PCIMulRW without the MAC 02/03 PLL bit. Admit only zero XID hardware
bits, never that historical driver's unknown-chip catch-all. Preserve the
existing modern bounds/ownership path. At the MAC's fixed PHYAR address,
use Clause 22 generic services for an external non-Realtek PHY, with no
Realtek page/vendor writes. Recognized Realtek PHYs retain their own services.
The same historical source defines TBI reset, negotiation and link registers:
for MAC 01 TBI use TBICSR reset with bounded polling, enable/restart
negotiation, require completion before carrier, and publish 1000/full.
No MDIO transaction or copper PHY power-down applies to TBI. The common
MAC/DMA stop barrier and platform D0 policy remain authoritative. This is
an additional historical-source adaptation, not code present in v6.12.
The complete historical source and its release's `COPYING` are preserved
under `third_party/linux-r8169-6.12/historical/`, separately from the v6.12
files. Its own deterministic subset archive, original Git blob IDs and
SHA-256 values are recorded in `UPSTREAM.json.historical_adaptation` and
checked by the host source oracle. This closes the historical donor's
source-preservation gap without changing the v6.12 archive or claiming a
full kernel release archive.

Research and contract, 2026-11-25. Implements directive `fx-netr8169` on the
existing `netif` lifecycle; no new network subsystem or userspace ABI.

`fx-netfix` admission update: retain MAC 02–06 and their exact Linux v6.12
PHY/start paths, and admit the upstream PCI aliases 10ec:8129, 1186:4300,
1186:4302, 1259:c107, 16ec:0116 and 1737:1032 (subsystem device 0024).
Each alias still requires a known XID and copper PHY. Link sampling follows
[genphy_update_link](https://github.com/torvalds/linux/blob/v6.12/drivers/net/phy/phy_device.c):
BMCR_ANRESTART suppresses carrier; autonegotiation also requires the current
BMSR_ANEGCOMPLETE. Read BMSR twice for latch-low link; stale MAC PHYstatus
cannot override incomplete negotiation. PHY I/O failures return UNKNOWN
with the existing fault/quarantine policy. Test restart, incomplete, forced
mode and resume transitions on every MAC version.

The upstream chip table's later PCIe families are recorded as absent separately,
without invented sequences. Realtek's [RTL8168B datasheet](https://ftp.infania.net/pub/Windows%20Drivers/Realtek/NIC/RTL8168B_Datasheet_1.1.pdf)
dates its first revision 2005-01-17; the [RTL8101E datasheet](https://www.bitsavers.org/components/realtek/RTL8101E_200604.pdf)
dates its first revision 2005-11-11. The original [RTL8111 datasheet](https://pccomponents.com/datasheets/RLTK-RTL8111.pdf)
dates its first revision 2004-08-19; therefore PCIe as a whole cannot be
classified as post-2004. The continuation above restores MAC 11's exact
match and separately adapts historical MAC 01. The original 2004 part's
correspondence remains a qualification gap. No admitted MAC names firmware;
no firmware service call or payload applies to MAC 01–06/11.

Primary inputs are Linux **v6.12**:
[r8169_main.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_main.c),
[r8169_phy_config.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_phy_config.c),
[r8169.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169.h),
and [Realtek PHY driver](https://github.com/torvalds/linux/blob/v6.12/drivers/net/phy/realtek.c).
Unmodified source and license live in `third_party/linux-r8169-6.12/`;
`PATCHES.md` records the platform adaptation and upstream path coverage.

The matrix names RTL8169/8110 but supplies no board/subsystem list. Bind
Realtek PCI IDs `10ec:8169` and `10ec:8167`, then require the **upstream XID
match** for MAC versions 01–06 (original 8169, S, SB, SCd, SCe).
The continuation adds three upstream 8168 identities for MAC 11 only.
Reject unknown XIDs and TBI on MACs other than 01. MAC 01/TBI uses the
separately pinned historical source above; do not apply its old catch-all.

Use BAR0 port I/O, preserving byte/word access widths without changing the
shared MMIO interface. Claim before writes, refuse firmware-active DMA,
reset and initialize with bus mastering disabled, then start only after the
common layer enables mastering. Eight RX/four TX 16-byte descriptors use the
existing seven-page allocation (28 KiB), 256-byte aligned descriptor bases,
2 KiB private buffers, 32-bit addresses, OWN/EOR/FS/LS and compiler DMA
barriers on coherent x86. Disable offload/VLAN/jumbo features; the netif
contract accepts copied Ethernet frames up to 1514 bytes. RX length includes
FCS; never copy before ownership, address, flags and length validation.

Preserve all early-chip PHY batches, SC magic register/66 MHz distinction,
PLL and PCI multiple-read/write bits, descriptor high-before-low order,
autonegotiation at 10/100/1000, and the Gigabyte SC PHY quirk. Read permanent
MAC from the EEPROM-autoloaded MAC registers as upstream does. Never write
EEPROM. Admit a valid Realtek copper PHY, reset it with bounded MDIO waits,
advertise abilities without pause (the seam has no pause policy), and report
speed/duplex from PHYstatus. Link interrupts trigger immediate resampling;
the common periodic poll also handles a lost interrupt.

Normal filtering accepts the station address, broadcast and all multicast:
the existing seam has no multicast membership callback. Promiscuous mode is
an explicit reversible operation, using upstream receive mode programming.
No unconditional unicast promiscuity. IRQ only masks/acknowledges/publishes;
RX/TX and errors run in the worker. Descriptor completion is authoritative,
including missed IRQs. TX timeout/system error use the bounded recovery
below; absent hardware, corrupt DMA and unproved reset/stop enter the existing
quarantine with retained claims/pins. Packet errors are counted and dropped
without panic.

Suspend uses the shared stop/retained-DMA barrier; resume replays complete
MAC/PHY/ring initialization and restores the receive mode, without replaying
old traffic. Wake-on-LAN and EEPROM programming have no netif API and are
not exposed. Host register/DMA models must cover each XID, source sequence
replay, traffic both ways, wrap/full rings, link loss, faults, ownership and
two suspend/resume cycles. Real-board traffic, power and tester logs remain
lead qualification; a host pass is not hardware admission evidence.

## Round 2: recovery and tally contract (2026-11-25)

Linux v6.12 `rtl_reset_work`, `rtl8169_cleanup`, `rtl_task` and
`rtl8169_pcierr_interrupt` distinguish recoverable timeout/PCI errors from
device removal. Replay cleanup/reset/ring initialization/MAC start in the
existing thread worker, under the device mutex and with device interrupts
masked. Prove reset/idle before rewriting any DMA descriptor; never replay
outstanding TX. Preserve claims, allocation, receive mode and interface
generation. Clear PCI status error bits with a 16-bit W1C write, preserving
command and unrelated status bits. A second recovery within one second,
an absent device, descriptor corruption, or any unproved step quarantines.
The rate bound replaces Linux's unrestricted scheduled retries. Shared-bus
reset is not exposed. PCIe MAC 11 endpoint preparation is described above.

Port `rtl8169_do_counters` and the early-chip offset rule: the first 64 bytes
of the upstream tally layout occupy aligned offset 512 of the existing DMA
allocation, outside all rings and packet buffers. Private software state
follows at offset 640. No allocation, memory ceiling or public ABI changes.
Write high address, commit, low address, then CounterDump; never CounterReset
on MAC 02–06. Establish a baseline after enabling RX because these counters
survive MAC reset. Subsequent dumps run once per second without busy-waiting
in the worker, with a ten-millisecond completion deadline (upstream's
1000 x 10 us). An uncompleted dump is a bounded failure with pinned memory.
Preserve the full early-chip tally snapshot for diagnostics; merge hardware
TX errors with descriptor errors using their cumulative maximum to avoid
double counting. Add 16-bit wrapping missed-RX deltas to dropped/error
counts. Retain software packet/byte/queue counters: tally packets include
frames rejected by the copied-frame seam. Rebaseline on platform resume
without erasing reported software totals. Hardware counter reset at power
loss and narrow-counter wrap require explicit model tests.

Linux firmware units have no operation for the admitted MACs: no chip
entry names firmware. PCIe paths for MAC 11 are adapted above. LED class
registration on MAC 11 is optional Linux control glue; preserve firmware
LED settings because the CiukiOS seam has no LED control operation. Existing
F6 contract defers WOL, offload, VLAN and jumbo; ethtool/EEPROM programming
have no CiukiOS control interface. These are explicit platform adaptations,
not evidence of executing every original Linux translation unit unchanged.

The upstream admission/start audit also requires two base-path quirks:
clear Config2.MSIEnable before using shared INTx (`rtl_alloc_irq`), preserving
its 66 MHz clock status; always set CPlusCmd.RxVlan for MAC 05 (SCd), as
upstream does to avoid losing interrupts under load. This hardware workaround
does not enable a VLAN service. Accept only its defined RX metadata shape,
drop tagged frames without copying/delivering their stripped payload, clear
metadata when recycling, and preserve untagged traffic. Other revisions keep
VLAN stripping disabled. The model must check both quirks through initial
start, reset recovery and resume, including malformed metadata failures.

## Round 3: PHY timing and queued TX progress (2026-11-25)

Rechecked the pinned [Linux PHY library](https://github.com/torvalds/linux/blob/v6.12/drivers/net/phy/phy_device.c),
`phy_poll_reset`, `genphy_soft_reset`, `genphy_config_advert` and
`genphy_restart_aneg`, against the current adapter. Replace the adapter's
100 ms PHY reset cutoff with upstream's 50 ms polls over 600 ms, followed
by the mandatory 1 ms settling interval. Set ANRESTART together with RESET
for automatic negotiation. Retain the bounded MAC/MDIO waits unchanged.
Mask only advertised capabilities/pause bits in MII_ADVERTISE and gigabit
advertisement bits in MII_CTRL1000, preserving selector/reserved and board
master/slave settings. Do not access CTRL1000 on a PHY without extended
status. Retain the explicit RTL8211C master workaround. Host evidence must
include slow resets through the last retry, stuck reset, post-reset settling,
restricted PHY abilities and preservation of unrelated register bits.

The pinned `r8169_main.c` `rtl_tx` reissues TxPoll when completion retires
part of a burst but descriptors remain queued: closely spaced doorbells
can be lost. Port that progress rule into the serialized netif poll, once
per completion pass, with the DMA barrier before TxPoll. Do not retry on
an empty ring or a pass with no completion. Model dropped doorbells,
partial DMA progress, wrap, shared/missed IRQ, both traffic directions and
absence of unnecessary reset, error or duplicate transmission.

## Round 4: exact PHY admission and resume (2026-11-25)

The pinned [Realtek PHY driver](https://github.com/torvalds/linux/blob/v6.12/drivers/net/phy/realtek.c),
`rtlgen_match_phy_device`, `rtlgen_supports_2_5gbps`, `rtlgen_resume` and
`realtek_drvs`, does not admit every PHY sharing the vendor/model prefix.
Replace the adapter's masked generic matches with exactly `001cc800`,
`001cc910`, `001cc912` and `001cc913`, whose applicable services are ported.
For `001cc800`, replay page `0xa61`, register `0x13`, return to page zero,
and reject MDIO_PMA_SPEED_2_5G (bit 13, from the upstream
[MDIO definitions](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/mdio.h)).
Never silently use gigabit glue for the RTL8226 path selected by that bit.
Propagate MDIO selection/read/restore failures instead of upstream's
boolean fallback on a read error. Attempt page-zero restoration even when
the probe fails; retain the shared quarantine/pin policy on any failure.

Replay `rtlgen_resume`'s 20 ms settling delay after clearing power-down for
the generic PHY, on initial admission and each resume. The three explicit
8211 variants keep their own upstream callbacks without this extra delay.
The model must distinguish high PHY pages, enforce the delay before batch
programming, reject neighboring IDs, test each failed probe operation, and
cover power replay without traffic from before suspend. These changes need
no new platform service, allocation or public header.


## Complete named chip accounting

This inventory is derived from the pinned Linux v6.12
[`rtl_chip_infos`](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_main.c).
Every named record is listed, including versions 43/48 selected by the
non-gigabit remap and version 53 without firmware. `implemented` describes
the adapter, not board qualification. `absent` also applies when the chip
shares an admitted PCI identity. The ledger's absent row enumerates these
same MAC records; it must not be interpreted as covering only its eight
unique later PCI IDs. Historical MAC 01 is additional to this v6.12 table.
No firmware service is invoked for an absent chip.

The source oracle executes the production XID decoder for every 12-bit
TxConfig field, both with zero and set low bits, against the upstream match
priority. It permits only MAC 02–06 plus the two explicitly restored
historical cases 01/11. The attachment model separately refuses every
upstream later match value on the admitted PCI and all three PCIe aliases,
before reset, PHY operations, descriptor setup or start. Existing quarantine
retains claims and pins with bus mastering and INTx disabled.

| MAC | Upstream name | Adapter tier | Upstream firmware operand |
| --- | --- | --- | --- |
| 02 | RTL8169s | implemented | none |
| 03 | RTL8110s | implemented | none |
| 04 | RTL8169sb/8110sb | implemented | none |
| 05 | RTL8169sc/8110sc | implemented | none |
| 06 | RTL8169sc/8110sc | implemented | none |
| 07 | RTL8102e | absent | none |
| 08 | RTL8102e | absent | none |
| 09 | RTL8102e/RTL8103e | absent | none |
| 10 | RTL8101e/RTL8100e | absent | none |
| 11 | RTL8168b/8111b | implemented | none |
| 14 | RTL8401 | absent | none |
| 17 | RTL8168b/8111b | absent | none |
| 18 | RTL8168cp/8111cp | absent | none |
| 19 | RTL8168c/8111c | absent | none |
| 20 | RTL8168c/8111c | absent | none |
| 21 | RTL8168c/8111c | absent | none |
| 22 | RTL8168c/8111c | absent | none |
| 23 | RTL8168cp/8111cp | absent | none |
| 24 | RTL8168cp/8111cp | absent | none |
| 25 | RTL8168d/8111d | absent | rtl_nic/rtl8168d-1.fw |
| 26 | RTL8168d/8111d | absent | rtl_nic/rtl8168d-2.fw |
| 28 | RTL8168dp/8111dp | absent | none |
| 29 | RTL8105e | absent | rtl_nic/rtl8105e-1.fw |
| 30 | RTL8105e | absent | rtl_nic/rtl8105e-1.fw |
| 31 | RTL8168dp/8111dp | absent | none |
| 32 | RTL8168e/8111e | absent | rtl_nic/rtl8168e-1.fw |
| 33 | RTL8168e/8111e | absent | rtl_nic/rtl8168e-2.fw |
| 34 | RTL8168evl/8111evl | absent | rtl_nic/rtl8168e-3.fw |
| 35 | RTL8168f/8111f | absent | rtl_nic/rtl8168f-1.fw |
| 36 | RTL8168f/8111f | absent | rtl_nic/rtl8168f-2.fw |
| 37 | RTL8402 | absent | rtl_nic/rtl8402-1.fw |
| 38 | RTL8411 | absent | rtl_nic/rtl8411-1.fw |
| 39 | RTL8106e | absent | rtl_nic/rtl8106e-1.fw |
| 40 | RTL8168g/8111g | absent | rtl_nic/rtl8168g-2.fw |
| 42 | RTL8168gu/8111gu | absent | rtl_nic/rtl8168g-3.fw |
| 43 | RTL8106eus | absent | rtl_nic/rtl8106e-2.fw |
| 44 | RTL8411b | absent | rtl_nic/rtl8411-2.fw |
| 46 | RTL8168h/8111h | absent | rtl_nic/rtl8168h-2.fw |
| 48 | RTL8107e | absent | rtl_nic/rtl8107e-2.fw |
| 51 | RTL8168ep/8111ep | absent | none |
| 52 | RTL8168fp/RTL8117 | absent | rtl_nic/rtl8168fp-3.fw |
| 53 | RTL8168fp/RTL8117 | absent | none |
| 61 | RTL8125A | absent | rtl_nic/rtl8125a-3.fw |
| 63 | RTL8125B | absent | rtl_nic/rtl8125b-2.fw |
| 65 | RTL8126A | absent | rtl_nic/rtl8126a-2.fw |
| 66 | RTL8126A | absent | rtl_nic/rtl8126a-3.fw |
