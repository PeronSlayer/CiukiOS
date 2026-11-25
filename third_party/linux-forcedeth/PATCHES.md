# CiukiOS adaptation ledger

The vendor `forcedeth.c` and Linux `GPL-2.0` file have no local source edits.
The complete driver is retained for provenance/review. The platform translation
is separate; it is not a claim that Linux's module API runs on CiukiOS.

All differences from upstream execution for the two selected early IDs:

- The first two `pci_tbl` entries become `nf_match` (Ethernet class required).
  No nForce3/later IDs, descriptor-v2/v3, MSI/MSI-X, management unit, checksum,
  VLAN/TSO, jumbo, high-DMA, gear-mode, power-gating or TX-pause feature is
  advertised: upstream's two matched entries have none of those capability
  flags. PHY-dependent Gigabit/RGMII paths remain implemented.
- Hardware declarations (upstream lines 56–554) become `net_forcedeth_hw.h`.
  `__le32` becomes `uint32_t` on the i686 little-endian target. Signed
  `(1<<n)` literals become `(1u<<n)` so bit 31 is defined under UBSan.
  The driver uses volatile ownership accesses and the existing DMA barrier.
- `mii_rw`, `reg_delay`, `phy_reset` and every `init_realtek_*`, `init_cicada`,
  `init_vitesse`, `phy_init` recipe are preserved in order in the platform
  callbacks/private PHY header. Types, context access, readl/writel and delay
  APIs become netif/net_io equivalents; function names have an `nf_` prefix.
  Linux per-device log statements become propagated errors. The Linux module
  parameters use their defaults (`phy_cross` disabled, `phy_power_down` false).
  The no-op `if (phy_power_down)` branch is omitted. Identification reads may
  report an absent PHY without faulting; failed reads of an identified PHY
  fault the device. PHY write error detectability remains upstream's.
- skb/map/unmap/NAPI/per-CPU counters/queue callbacks become copied frames,
  pinned coherent identity DMA, common netif statistics and one RX frame per
  worker pass. Eight RX/four TX 8-byte descriptors use the common seven-page
  arena; metadata occupies its unused 512-byte offset. Linux's ring tuning,
  allocation/refill timers and dynamic ring resizing do not exist in this
  fixed-allocation seam. Frame size is the existing 1514-byte netif cap,
  receive buffer size 1564. TX pads short frames and writes length minus one.
  Single-frame buffers need no Linux SG bookkeeping. Observing returned RX
  ownership is followed by the common coherent-DMA compiler barrier before
  payload reads; publication barriers precede returning ownership to hardware.
- `nv_probe` MAC byte-order handling, `nv_copy_mac_to_hw`, `nv_open`,
  `nv_start/stop_rx/tx`, `nv_txrx_reset`, `setup_hw_rings`, `nv_start_xmit`,
  `nv_tx_done` and `nv_rx_process` descriptor-v1 branches become the named
  netif lifecycle callbacks. MAC validity fails closed instead of selecting
  Linux's random fallback address. Firmware already loaded the MAC; there is
  no invented EEPROM command engine. `nv_getlen` ERROR4 handling (including
  upstream VLAN_HLEN behavior) and framing/subtract-one handling are retained
  with added header/length/address bounds before copies. Invalid frames are
  dropped/count errors; impossible DMA lengths/addresses fault the device.
  Preserve `nv_probe`'s warm-reboot pause recovery by starting/stopping TX
  before mastering is enabled; clear an inherited PHY BMCR power-down bit
  at the same point as `nv_open`.
- `nv_set_multicast` uses its IFF_ALLMULTI branch because the shared netif
  exposes no subscription list. Station unicast remains filtered. Promiscuous
  mode uses the upstream flag and stops RX around filter updates, preserving
  rings/TX and an already-stopped receiver; the common software bridge still
  validates its copied consumers.
- `nv_update_linkspeed` uses default autonegotiation, the same priority order,
  double BMSR read, interface/duplex/watermark/deferral/slot-time values and
  early-device RX-pause negotiation. Linux's manual ethtool/loopback mode is
  not exported by netif. TX/RX stop before changes; a lost link stops RX and
  the worker restarts it on link restoration. Link events expedite the common
  link deadline, whose periodic fallback replaces Linux's link timer.
  Round 2 preserves the full RX-pause advertisement table: local CAP alone
  cannot receive pause from an ASYM-only peer. The default CAP+ASYM pair and
  all other readback combinations follow upstream's RX decision exactly.
- The common shared INTx registry/mask/ack/pending-cause seam replaces Linux
  IRQ/NAPI registration. Keep the early-device timer IRQ (`0xff` mask);
  retire TX on every worker pass even without its completion interrupt.
  Linux IRQ optimization knobs/NAPI budgets become existing CiukiOS budgets.
- Busy/reset/setup/power/MII waits are bounded by count and elapsed time;
  long waits yield after each millisecond of polling. MMIO disappearance and
  failure of delays propagate. A setup/reset that Linux merely logs does not
  admit a running device here. Stop requires RX/TX idle before reset/base
  removal; errors retain claims, mapping and DMA through common quarantine.
  TX timeout/recovery-error likewise uses quarantine rather than resetting
  and reusing buffers whose DMA completion cannot be proved. Ordinary TX
  errors retire/count; zero-retry collision errors perform upstream's legacy
  backoff reseed with stopped engines. A per-device LCG seeded from MAC/time
  replaces Linux random bytes only for this non-security backoff seed.
- Suspend/resume uses the existing net_power callbacks, retaining generation,
  DMA/claims/IRQ membership. Stop masks IRQs, disables pause, proves idle,
  resets/detaches rings and restores reversed firmware MAC plus RTL8201
  crossover configuration. Resume reinstalls the retained valid MAC even
  after register loss, repeats PHY/init/start and restores promiscuity. It
  rebuilds controlled state instead of replaying every register (including
  read-only/W1C registers) as Linux's saved_config_space loop does. Wake-on-LAN
  is disabled; no Linux D-state/ethtool/diagnostic ioctl is exported.
- The existing net.c MMIO admission also accepts forcedeth BAR0. The driver
  maps a claimed uncached 4 KiB window (covers upstream's PHY-specific 0x600
  reset). PCI/registry/PMM/IRQ cleanup stays with the common owner. There is
  no new panic path, public SDK record, ABI constant or independent worker.

`tests/host/net/forcedeth_test.inc` supplies an independent register/DMA model
using hardware literals, full production attach/stop/power and ordered PHY
write traces. `run.sh` includes it through the normal nine-controller harness;
the real-stack i686 compile list and device catalogue include the new driver.
Round 2 adds all sixteen pause advertisement pairs, filter-only link updates,
half-duplex/incomplete negotiation and suspend with outstanding TX/RX frames
whose contents must not be replayed after resume.
The shared IRQ replay exposes its existing network invocation as `replay_net`
for focused validation and measures forcedeth plus its MMIO accesses alongside
the existing eight handlers.
The kernel build already discovers `drivers/*.c`; it needs no build variant.
