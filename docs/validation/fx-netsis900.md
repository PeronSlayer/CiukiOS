# SiS900/7016 host evidence

The native base Ethernet port is implemented against Linux v6.12
[sis900.c](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.c)
and [sis900.h](https://github.com/torvalds/linux/blob/v6.12/drivers/net/ethernet/sis/sis900.h).
See the [design contract](../design/net-sis900.md) and
`third_party/linux-sis900/{UPSTREAM.json,SHA256SUMS,PATCHES.md}` for exact
source identities, licensing and every adaptation. Source Git blob IDs
were independently obtained from the upstream GitHub connector and match
the vendored bytes. The source archive is a deterministic local package of
those exact inputs, not the complete Linux release archive.

The existing `net.c` owns admission, registry claims, pinned DMA, copied
packet queues, INTx budgeting, deadlines, quarantine, shutdown and retained
power transitions. No public ABI or SDK header changes were needed. The
private SiS arena occupies the same seven pages as the other ring drivers;
no system memory limits changed. This is not a physical memory measurement.

The owner's Windows 98 Resource Kit, chapter 29, "Architecture for the
Network Driver Interface Specification" (`build/rskt/wrkc29_4.htm` in the
lead checkout, read-only), describes the split between common wrapper
services and card-specific miniport behavior. This port follows that
separation through the existing native seam; it does not claim to execute
a Windows miniport binary or introduce another networking architecture.
No Resource Kit text/media is copied into tracked files.

## Verified on the host

All runtime host tests ran one at a time at nice level 19, with ASan and
UBSan and `ASAN_OPTIONS=detect_leaks=0` as explicitly required for this
sandbox. LeakSanitizer remains an outside-sandbox lead gate.

- `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/net/run.sh`:
  PASS, 5,506,001 checks across the production framework and nine NIC models
  after the round-2 additions (previous round: 4,669,429).
- `ASAN_OPTIONS=detect_leaks=0 nice -n 19 build/host/net_test --sis900`:
  PASS, 3,589,929 checks in the isolated SiS fixture, after the full compile
  (previous round: 2,753,357).
- The production device-inventory sanitizer test, using the exact compile
  flags from `scripts/test/host_kernel_tests.sh`: PASS, including SiS900
  catalogue binding and retained/quarantined device state.
- Thirteen network/inventory translation units compile with the production
  i686 flags, including the 4 KiB frame limit. This compiles objects only.
  `nm -g --defined-only` finds no duplicate strong definitions across them.
  The SiS object exports only `net_sis900` and `net_sis900_multicast`.
- SHA-256 manifests, Git blob identities and every archived file match.

The SiS register/DMA model exercises nine revision branches (00, 03, 80,
81, 82, 83, 84, 90, 91), both PCI IDs, arbitrary subsystem IDs and every
upstream PHY-table identity. The 630E fixture deliberately has no qualified
INTx route and therefore uses the common bounded polling fallback.
Assertions cover:

- Exact nine-bit EEPROM commands and 16-bit reads; MII preamble, command,
  turnaround, data and byte-wide write phases; absent PHYs.
- All four permanent-MAC paths, both ISA bridges, CMOS software-shadow
  restoration, shared EEPROM grant denial/EEDONE, invalid MAC/signature,
  reset failure, firmware-active/safe-mode/invalid-ID/BAR refusal.
- 720 paired successful RX/TX exchanges with repeated RX/TX ring wrap,
  maximum frames, short-TX padding, RX FCS stripping, independent copied
  buffers, mastering admission and descriptor-pointer checks.
- Read-to-clear ISR semantics, shared IRQ refusal, hard-IRQ masking without
  packet work/delays/allocation, and thread retirement without TX interrupts.
- RX overflow, CRC/alignment/length/frame errors, small runt/oversized wire
  packets as drops, empty-ring overrun recovery, each fatal PCI bus-error
  cause, corrupted DMA pointers/lengths/fragments, TX errors/full ring,
  TX deadline expiry, reset timeout and retained quarantine pins.
- Carrier down/up, negotiated half/full MAC configuration, incomplete
  autonegotiation, PHY selection/isolation, ICS1893, RTL8201, internal PHY
  reset, 630E/EA1/ET equalizer and 630B0 host-bridge equalizer, EDB burst limit.
- Both multicast table sizes, known Ethernet CRC hash, bounded list input,
  ALLMULTI/promiscuous transitions, and unchanged filter on rejected input.
- Two suspend/resume cycles on each hash-table generation, retaining claims,
  DMA and generation, cancelling outstanding TX after proven stop, restoring
  selective filters, and exchanging fresh RX/TX traffic after each resume.

## Continuation round 2

Rechecked the upstream hardware-function inventory against the native port
and existing ownership services. No additional runtime path or dependency
on the graphics lanes was identified. The original Linux translation unit
remains an unchanged provenance input; the adapted hardware implementation
is compiled in `net_sis900.c`, including `net_sis900_phy.inc` and the exact
upstream header. This is a native port, not a Linux module binary.

The round extends the model with independently scheduled read-to-clear TX
and RX reset completions and command-register idle. The oracle comes from
Linux v6.12 `sis900_reset` (lines 2456–2482), re-fetched through the GitHub
connector together with the header's reset status definitions. The port
already accumulated both events and additionally required idle; no runtime
change was needed. New assertions cover both event orders, empty samples,
repeated completion, and idle arriving after the two completions.

Missing TX completion, missing RX completion and persistent busy state each
terminate after exactly 1000 samples/delays. A failed delay terminates after
one sample. All four stop failures quarantine, disable mastering/IRQ, retain
all seven DMA pages and release no claim. Failed suspend and failed resume
also retain physical address, generation and all three quarantined claims.
Four corrupted TX-link/buffer cases cover both idle and outstanding
descriptors. Cold cable-down admission then recovery passes all four
10/100 half/full MAC settings with RX and TX traffic in each mode.

The full network regression, focused SiS model, production device-inventory
sanitizer fixture, thirteen production-flag i686 object compiles, duplicate
strong-symbol check and provenance checks all pass again. Exact commands
and logs are in the implementation report's Round 2 section. No public
ABI/SDK header or production runtime source was changed in this round.

## Qualification boundary

No QEMU, systemd scope, image build, i386 H1 execution or LeakSanitizer run
was performed. The directive does not name a SiS900 H1 adapter/gate, and none
exists in the network fixture. The lane's emulation matrix reports no stock
QEMU SiS900 device. Host register replay is not board qualification.

The lead must rerun the sanitizer commands with leak detection enabled,
apply its standard integration gates outside this sandbox, build the one
canonical image and collect exact PCI/revision/subsystem/PHY identities and
image-SHA-linked real-board/tester logs: sustained bidirectional traffic,
cable loss/recovery, multicast/promiscuous transitions, reset/error recovery
and suspend/resume. MSI/MSI-X, VLAN/jumbo frames, Wake-on-LAN controls and
Linux ethtool/ioctl/loopback interfaces are not exposed by the current seam.
The implementation report contains exact commands and the remaining gates.
