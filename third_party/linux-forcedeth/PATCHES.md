# CiukiOS adaptation ledger

Current production selection: whole Linux v6.12 units through `netlinux/`.
The final Round 3 section supersedes the historical translated-adapter and
not-yet-integrated accounts retained below.

The vendor `forcedeth.c` and Linux `GPL-2.0` file have no local source edits.
The complete driver is retained for provenance/review. The platform translation
is separate; it is not a claim that Linux's module API runs on CiukiOS.

The Round 4 provenance correction supersedes the earlier snapshot's claim
of exact original bytes: that snapshot removed upstream blank lines. The
source and license now match Linux v6.12 Git blobs
`720f577929dbf0a3386f84bf324e535e8e62b4c9` and
`ff0812fd89cc41fc1b1ed6732a621057d30ed2ad`. All nonblank lines are identical
to the earlier snapshot. The deterministic source subset, SHA-256 manifest
and checksum list were regenerated from those exact originals; source tests
check Git blob hashes, archive bytes and member metadata as well as SHA-256.
Restoring upstream blank lines also restores upstream line numbers (the
pre-scan shutdown starts at line 6016).

The host source oracle compares all 459 nonblank, noncomment hardware
declaration lines from `TX_WORK_PER_LOOP` through `NV_RESTART_RX` with
`net_forcedeth_hw.h`. The only normalized adaptations are whitespace,
comments, `__le32` to `uint32_t`, and unsigned one-bit shifts. This prevents
the production driver and its shared-header register model from agreeing
on an accidentally changed register, descriptor flag or PHY constant.

The `fx-netfix` update supersedes the original two-ID restrictions below.
All eleven `pci_tbl` entries through MCP04 use their upstream capability
flags, descriptor-v1/v2/v3, error/length/last bits, watermark, slot-time and
reset/setup/kick control bits. Descriptor-v3 uses 16-byte high/low/VLAN/flags
records and zero high address registers on this 32-bit DMA platform. Eight
RX/four TX slots still fit the same seven-page arena. Four outstanding
single-frame TX descriptors cannot reach the upstream sixteen-packet
CK804/MCP04 hardware limit; the large-ring ownership queue is unnecessary.
No admitted ID has power-control, management-unit, MSI or TX-pause flags.
RX checksum/TSO and VLAN acceleration stay disabled at the copied-frame seam.

`nv_probe`'s MIIMask/AdapterControl.RUNNING/MIIStatus ordering now precedes
all PHY accesses, including resume. V1 hardware statistics on CK804/MCP04
are read-to-clear in `nv_update_stats` order, retained as 64-bit private
counters, sampled once per second and on stop, and rebaselined on init.
Hardware and descriptor error totals are merged by cumulative maximum;
software packet/byte counters retain their copied-frame meaning. Alignment
minus extra-byte errors are bounded against transient underflow. Timer IRQ
is selected only by the upstream DEV_NEED_TIMERIRQ capability. Later donor
IDs are ledgered as absent; no upstream original file is modified.

All differences from upstream execution for the two selected early IDs:

- The first two `pci_tbl` entries become `nf_match` (Ethernet class required).
  No nForce3/later IDs, descriptor-v2/v3, MSI/MSI-X, management unit, checksum,
  VLAN/TSO, jumbo, high-DMA, gear-mode, power-gating or TX-pause feature is
  advertised: upstream's two matched entries have none of those capability
  flags. PHY-dependent Gigabit/RGMII paths remain implemented.
- Hardware register, descriptor and PHY declarations become `net_forcedeth_hw.h`.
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

## fx-netport: complete original-unit compiler input

The private `netlinux/build.py` verifies the donor manifest, then generates
`ciuki_forcedeth/forcedeth.c`. The full original unit is included by the thin
wrapper, with only these substitutions (the archived donor stays unchanged):

- `RX_RING_DEFAULT` 512 to 8, `TX_RING_DEFAULT` 256 to 4: the existing
  seven-page DMA arena is the ceiling. Original one-empty-slot accounting
  yields seven usable RX/three usable TX descriptors; no hardware or memory
  limit is raised. ethtool ring resizing is not exported by the native seam.
- Five `(1<<31)` descriptor/setup constants become `(1u<<31)`, preserving
  the i686 bit pattern while avoiding signed-shift undefined behavior.

- `reg_delay` latches a private owner fault before returning its existing
  timeout code. This preserves the upstream wait/count and prevents silent
  timeout admission where Linux merely logs the error.

The wrapper enables the original suspend/resume code with `CONFIG_PM_SLEEP`.
It sets `phy_power_down=1` to prevent original close from restarting a wake
receiver after draining its skbs; MSI/MSI-X and high DMA parameters are zero.
The shared services use UP serialized statistics, borrowed PCI resources,
linear copied skbs, INTx and disabled wake. No MSI or offload service is
advertised. This original-unit harness is not yet production integration;
the translated-driver account above still describes the production build.

## fx-netport native boundary and error accounting

The private original-unit wrapper exports a descriptor/ring-register guard,
original stop/reset idle proof and original link refresh for the shared native
callbacks. It does not install the original handler in hard IRQ context. The
shared top half masks/acknowledges fixed causes and the worker replays them
once through the original register reads. Coherent and streaming extents are
checked against the current private allocation/mapping records before original
callbacks run. No donor archive or original source file was changed.

Additional checked substitutions in generated `forcedeth.c`:

- Saturate `rx_frame_align_error - rx_extra_byte` at zero when independently
  sampled clear-on-read counters temporarily disagree. Native publication
  remains monotonic, and descriptor error counts provide a floor for parts
  with no hardware statistics. A mapping records an error only once.
- `mii_rw` latches errors/all-ones values outside normal PHY-ID discovery;
  absent IDs during the original scan remain a normal rejection.
- `nv_update_linkspeed` returns down while BMCR reset/restart remains active.
  Original latch-low sampling and autonegotiation-complete checks remain.

Private native recovery permits one original close/open cycle after an idle
proof, within a 2 s operation deadline; a second stall faults and retains
ownership. The existing production translation is still selected until the
native build/framework integration and full regression migration are complete.

## fx-netport Round 3 production selection (current)

This section supersedes earlier statements that the translated entry point is
still selected. `scripts/build_kernel.py` compiles the complete original units
through `netlinux/`; the production `net_*.c` entry point is thin native glue.
The previous translation is only a host reference fixture under
`tests/host/net/reference/`, and is never a production compiler input.
The actual network-framework harness links the production entry points and
original units, testing attach/IRQ/worker/rings/link, repeated power transitions,
receive-mode preservation and quarantine. The native seam reserves the final
256 bytes of the existing descriptor page for checked receive-mode state;
physical DMA pages remain seven. The private Linux service captures permanent
addresses at registration, aligns multicast records for donor word accesses,
and translates wrapping i686 timer deadlines into the native 64-bit epoch.
No immutable donor/archive bytes or public ABI records were modified.

The shared 64 KiB private-record limit charges rounded page allocations and
heap classes including headers, rather than payload bytes. Host coverage
checks exact exhaustion/refusal and cleanup without increasing the limit.
