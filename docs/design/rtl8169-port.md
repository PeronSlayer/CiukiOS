# RTL8169/8110 PCI port

Research and contract, 2026-11-25. Implements directive `fx-netr8169` on the
existing `netif` lifecycle; no new network subsystem or userspace ABI.

Primary inputs are Linux **v6.12**:
[r8169_main.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_main.c),
[r8169_phy_config.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169_phy_config.c),
[r8169.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/realtek/r8169.h),
and [Realtek PHY driver](https://github.com/torvalds/linux/blob/v6.12/drivers/net/phy/realtek.c).
Unmodified source and license live in `third_party/linux-r8169-6.12/`;
`PATCHES.md` records the platform adaptation and upstream path coverage.

The matrix names RTL8169/8110 but supplies no board/subsystem list. Bind
Realtek PCI IDs `10ec:8169` and `10ec:8167`, then require the **upstream XID
match** for MAC versions 02–06 (8169S, 8110S, SB, SCd, SCe). Reject unknown
XIDs, PCIe 8168/8111 and TBI/fiber. Linux 6.12 explicitly removed MAC version
01; supporting that chip requires a separately pinned older source and lead
scope decision. Do not guess its sequences or label it supported.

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
The rate bound replaces Linux's unrestricted scheduled retries; shared-bus
reset and PCIe ASPM changes are inapplicable to this PCI-only binding.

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

Linux firmware/LED/PCIe source units remain preserved but are inapplicable
to these MACs: `rtl_chip_infos` has no firmware for 02–06 and the probe
calls `rtl8168_init_leds` only for MAC > 06. Existing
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
