# Linux v6.12 r8169 PCI source and CiukiOS adaptation

Current production selection: whole Linux v6.12 units through `netlinux/`.
The final Round 3 section supersedes the historical translated-adapter and
not-yet-integrated accounts retained below.

## fx-netport firmware original-unit harness

`src/kernel/drivers/netlinux/r8169_firmware.c` compiles the entire unchanged
`upstream/r8169_firmware.c`, including its parser, action validation and
interpreter, through private headers. Its three external functions are
namespaced as `nlc_rtl_fw_*` to avoid Linux-library collisions. Source bytes
and hashes are unchanged; this unit has no source patch. The service adapter
validates the exact donor firmware filenames, propagates missing-file and
format errors, and pairs native service handles with allocation destructors.
The service owns stable bytes until release; no binary image is bundled.
Host checks exercise valid action execution, delays, invalid opcodes, invalid
sizes, service errors and explicit/owner cleanup. The native VFS binding and complete MAC/PHY unit compilation are now implemented below; production registry wiring remains outstanding. This does not
supersede the existing translated production adapter described below.

## fx-netport complete MAC/PHY compiler inputs

`netlinux/build.py` verifies all v6.12 donor hashes before compilation.
`r8169_phy_config.c` is compiled completely and unchanged, with its external
MAC calls resolved to the complete original `r8169_main.c`, not test stubs.
All external names use the private `nlc_` namespace. The generated MAC input
has these listed source substitutions; the archived originals stay unchanged:

1. `NUM_TX_DESC` 256 to 4, `NUM_RX_DESC` 256 to 8.
2. `R8169_RX_BUF_SIZE` 16383 to 2047 (hardware maximum register: 2048).
3. The sole `alloc_pages_node` RX call becomes
   `nlc_linux_rx_page(node, GFP_KERNEL, 0)`: a private buffer record borrows
   a 2 KiB slot of the existing arena. Linux physical pages are not emulated
   by allocating additional runs. Existing map/unmap/sync calls validate the
   independent bus address and owned extent.
4. `rtl_loop_wait` latches an owner fault on its existing timeout return.

Rings, counters and frame storage stay within the seven-page DMA arena.
Coherent allocation reuses freed extents. The common registration service
clears offload/jumbo features through the original driver's feature method.
Optional clocks are absent, autonomous runtime sleep is refused, and early
PCI mastering is deferred until published RX mappings exist. The PHY service
binds only the four explicitly implemented early dedicated identities; its
C22 reset, negotiation and RTL8211/B/C operations follow v6.12 phy_device.c
and realtek.c. Other PHY identities fail `EUNATCH`; this is an incomplete
service admission set, not a claim that every donor MAC is now supported.

Original-code host models execute PCI MAC 02–06 probe, rings, TX/RX wrap,
interrupts, link, suspend/resume and removal. The firmware VFS service uses
`FOLDER_ID_FIRMWARE`, read-only/deny-write handles, a 64 KiB size cap, one
owned image per device and paired release; it is tested through real VFS
entry points with failure fixtures. No firmware payload is added. Native
build/registry replacement and historical MAC 01/11 restoration remain open.

The files under `upstream/` are byte-for-byte original Linux v6.12 files,
including the complete MAC, PHY configuration and firmware units, plus the
Realtek PHY library driver. `COPYING` is the upstream GPL-2.0 license file.
Copyright notices remain in every source. `UPSTREAM.json` records original
paths, Git blob IDs, SHA-256 values and the source archive hash.
`linux-r8169-v6.12-source.tar.xz` is a deterministic **subset source archive**
of those exact bytes, with zero tar mtimes/UIDs; it is not represented as the
full Linux release tarball. No binary firmware is bundled: MAC 02–06/11 have
no firmware name in upstream `rtl_chip_infos`; historical MAC 01 uses none.

`fx-netfix` supersedes the two-Realtek-ID admission restriction below with
all eight early PCI aliases from `rtl8169_pci_tbl`, preserving the Linksys
subsystem-device restriction and the existing exact MAC 02–06 XID/PHY gates.
The per-version PHY/start batches stay unchanged. `genphy_update_link`
(Linux v6.12 PHY library) supplies the BMCR_ANRESTART and BMSR_ANEGCOMPLETE
guards; two BMSR reads handle latch-low link before trusting MAC media bits.
Restart/incomplete negotiation returns DOWN with zero speed/duplex; MDIO
failure faults the device. The host model now completes negotiation by
default, with independently controlled restart/completion states for tests.

All later `rtl_chip_infos` families/PCI IDs remain explicitly absent in the
ledger. No admitted early entry names firmware, so firmware service calls
are inapplicable. The 2004 original RTL8168/8111 versus the 2005 B silicon
remain a documented correspondence gap,
not an inferred chip mapping (see `docs/design/rtl8169-port.md`).

Round 3 accounts for each of the donor's 46 named `rtl_chip_infos` records
in the design note, including exact firmware operands. The ledger's absent
row explicitly enumerates all 40 unported named versions, including later
XIDs sharing an implemented PCI identity. The source oracle checks both
against the pinned donor. It executes the production decoder for all 4096
TxConfig high fields with zero/all-one lower bits (8192 calls), then compares
admission to the donor's ordered active matches plus the two documented
historical restorations. The register model also refuses every distinct
active later XID value on PCI and all three admitted PCIe identities before
reset, PHY, ring publication or start. No later chip recipe is substituted.

### Translation-unit and service accounting

This inventory is explicit about the continuation's build requirement;
preservation in the source archive does not mean a Linux unit was compiled.

| Donor unit | Executed CiukiOS adaptation / service |
| --- | --- |
| `r8169_main.c` | `net_r8169.c`: PCI/XID admission, MAC initialization, descriptor ownership, interrupt/worker processing, filtering, recovery, counters and power callbacks. Existing netif supplies registry claims, pinned DMA, INTx, serialization and device lifecycle. Later XIDs are refused. |
| `r8169_phy_config.c` | `net_r8169_phy.inc` plus `r69_phy_init`: complete admitted per-version batches; later-version batches have no admitted device. |
| `realtek.c` | Exact generic/8211/B/C selection, generic 2.5G exclusion, reset/negotiation, master and suspend/resume callbacks in `net_r8169.c`; existing net_io supplies bounded MDIO waits and schedulable settling. |
| `r8169_firmware.c` | No admitted chip has a firmware operand. No service stub, successful fake load or firmware payload is used. The complete donor unit is retained as source for the absent later versions. |
| `r8169_leds.c` | Linux LED class registration/removal is not exposed by netif; no LED class object is allocated. MAC 11 preserves board LED settings. The donor unit is retained as source. |
| `r8169.h`, `r8169_firmware.h` | Linux private interfaces remain donor headers; the adapter uses private netif types and has no Linux exported symbols or new public ABI. |

The MAC 01/TBI behavior is separately attributed to the historical blob in
`UPSTREAM.json`; it is not inside the v6.12 archive. The complete original
`r8169.c` (75,809 bytes) and that release's original `COPYING` are preserved
in `historical/` and `linux-r8169-v2.6.20-rc7-source.tar.xz`. The GitHub
blob/contents API supplied these bytes; their Git blob IDs match
`577babd4c9386559001b725e030f9b56b878a894` and
`ca442d313d86dc67e0a2e5d584b465bd382cbf5c` respectively. The manifest's
`historical_adaptation` records their original paths, independent SHA-256
values and archive hash. This is a separate deterministic source subset,
not a full release; the v6.12 archive and its hashes remain unchanged.
The source oracle checks both historical files and the complete archive,
including its zero timestamps/ownership and fixed modes. These sources
are preserved for attribution and distribution, not compiled as Linux
translation units or included into the adapter.

None of these NIC paths
uses xddx/DRM or needs a GPU-lane interface. Compiling the original Linux
translation units would require a separately specified Linux netdevice,
phylib, PCI, skb/NAPI, workqueue and module compatibility contract; these
adapters do not claim to provide one.

The publisher's complete `linux-6.12.tar.xz` is still absent locally.
`UPSTREAM.json.publisher_release` records its URL and expected SHA-256 from
the publisher's online checksum list, separately from the verified subset.
No verification of a locally downloaded full release is claimed.

Start verification masks ChipCmd enable/reset bits, allowing independent
read-only RxBufEmpty status; it does not require the full byte to equal the
enable command. The model exposes that status bit during every lifecycle.

There are **no edits to upstream files**. The build compiles
`src/kernel/drivers/net_r8169.c` and its generated data include, rather than
Linux kernel networking/module glue. This is a source-derived port of the
early PCI and first PCIe **base Ethernet paths**, excluding later r8168/8125 or
a Linux module running unchanged. These are all adaptations:

| Linux input | CiukiOS replacement / difference |
| --- | --- |
| PCI IDs and `rtl8169_get_mac_version` | All eight early PCI identities, plus three 8168 aliases restricted to MAC 11. Exact MAC 02–06 XIDs, restored 300/7c8 for MAC 11 and historical zero XID for MAC 01. TBI only on 01; no unknown revision catch-all. |
| PCI driver registration, BAR1 MMIO, DMA APIs, skb/NAPI/netdevice | Existing exclusive netif admission/claims, BAR0 byte/word/dword port I/O, coherent x86 contiguous DMA, copied private frames, shared INTx and bounded worker. No Linux scheduler, skb or module symbols exported. |
| `rtl_hw_reset`, `r8169_mdio_read/write` | Same reset command, 100 x 100 us MAC reset bound, 20 x 25 us MDIO polls and mandatory 20 us spacing. Propagate write/read/delay failures instead of void writes/log-only waits. |
| `r8169_hw_phy_config` PCI cases | Every register/value and its order from the S (02/03), SCd (05), SCe (06) batches preserved verbatim in `net_r8169_phy.inc`. SB (04) uses paged write 2:1=90d0. MAC 11 adapts rtl8168bb page 1:22 bit 0 and 1:16=f41b, then page 0. MAC 01 has no vendor batch. Remaining scripts apply to absent later XIDs. |
| `rtl8169_init_phy`, PHY library | PCI latency/cache-line bytes, 0x82=1, Gigabyte 1458:e000 SC quirk, generic reset, copper abilities and restart autonegotiation. RESET includes ANRESTART; upstream 50 ms reset polls over 600 ms plus 1 ms settling replace the earlier 100 ms adapter cutoff. Capability/pause masks preserve the ANAR selector/unrelated bits and CTRL1000 master preferences; no CTRL1000 access without extended status. Page writes restore the previous page. Realtek vendor-generic PHY, 8211 autoneg quirk (after generic negotiation), 8211B suspend/resume and 8211C master workaround retained. No external-PHY scan (upstream bus exposes address 0). PHY IRQ service is replaced by MAC LinkChg plus periodic sampling. |
| `rtl_alloc_irq`, `rtl_hw_start_8169`, `rtl_hw_start`, `rtl_rar_set` | On MAC 02–06 Config2.MSIEnable is cleared/read back with config registers unlocked, preserving the 66 MHz status bit before shared INTx use. Same PLL/multiple-read/write, SC magic/66 MHz distinction, no early TX, no interrupt mitigation, MAC high/low and PCI commits, descriptor high-before-low, start then RX/TX configuration. CPlusCmd disables checksum/DAC/interrupt-timer offloads; VLAN stripping is disabled except mandatory MAC 05 RxVlan (upstream SCd interrupt-loss workaround). 8 RX/4 TX descriptors replace 256/256. RxMaxSize/buffer bound 1536 replaces the Linux 16 KiB allocation (netif MTU 1500); jumbo disabled. Firmware MAC autoload read before reset, retained across resume and restored before enabling RX/TX. Invalid MAC is rejected by shared admission; no random replacement. |
| `rtl_set_rx_mode` | Exact all-multicast branch and explicit promiscuous bit. No multicast-list callback exists in the seam; no per-group hash API is fabricated. Error/runt acceptance remains off. |
| `rtl8169_start_xmit`, `rtl_tx`, `rtl_rx` | Private linear frame per TX descriptor, software zero-padding, OWN last, no checksum/TSO/scatter-gather/VLAN service. EOR ring wrap; validate DMA address/high half/options/EOR after ownership return, then lengths/fragments/error summary before RX copy; strip FCS. SCd permits only RxVlanTag plus the 16-bit tag in RX opts2: tagged payload is dropped without delivery/copy, and opts2 cleared before recycle. All other unexpected opts2 bits fail closed. Descriptor completion works without IRQ. TX error-summary bit 23 is also checked, corroborated by FreeBSD releng/14.2 `sys/dev/rl/if_rlreg.h` lines 674–686; no FreeBSD source is copied. Packet errors are dropped/recycled and counted. |
| interrupt, timeout/reset work | Mask/W1C/pending in shared INTx; worker handles descriptors and link resampling, enables RxOverflow monitoring as well as upstream early interrupt causes. `rtl_tx` completion reissues one TxPoll after partial burst retirement with still-owned TX, preserving the upstream lost-doorbell workaround; no completion or empty ring does not trigger a retry. `rtl_reset_work` cleanup/reset/ring/start replay runs under the existing worker mutex for timeout and SYSErr; PCI errors use exact 16-bit status W1C (`0xf900`), preserving command/status bits. DMA reuse follows verified reset/idle; outstanding TX is discarded/counts as dropped. Claims, allocation, generation and filtering are retained. A second recovery within one second, corrupt DMA, absence, failed PCI acknowledgement or unproved reset/start quarantines. No shared-bus reset, extra task or panic path; MAC 11 endpoint PCIe preparation is described below. |
| `rtl8169_do_counters`, counter offsets, `get_stats64` | Exact 64-byte early-chip tally prefix at aligned offset 512 of existing DMA; private state at 640, statically proven outside rings/buffers. High/commit/low/dump sequence, no CounterReset on 02–06. Initial/resume baseline follows RX enable; final snapshot precedes cleanup. Periodic once-per-second dumps finish asynchronously in the worker with a 10 ms deadline, replacing Linux's 1000 x 10 us busy wait; baseline/final waits keep that bound. Both tally address halves are verified before consuming DMA. Hardware TX errors and descriptor errors use their cumulative maximum; missed-RX deltas wrap at 16 bits and count drops/errors. Packet/byte/queue/IRQ/quarantine counters stay software-based. Full early tally snapshots remain private; no ethtool/statistics ABI is invented. Rebaseline after power loss preserves reported totals. |
| cleanup, suspend/resume, WOL/runtime PM | Close RX acceptance, mask/ack, StopReq/100 us, MAC reset, clear DMA bases, PHY power-down. Shared netif power barrier disables bus mastering, retains claims/DMA/IRQ identity; resume replays the complete init/start path and prior receive mode, clearing old TX. Shared power layer owns platform sleep/D0; no NIC-specific D3/runtime-PM/WOL/LED/ethtool/EEPROM-write API is added. |

For integrated PHYs, Round 4 corrects PHY admission in the row above: only the exact
generic ID `001cc800` and exact 8211/B/C IDs `001cc910/12/13` are admitted.
The earlier masked vendor-prefix fallback was too broad and is removed.
The generic ID replays upstream `rtlgen_supports_2_5gbps`'s page `0xa61`,
register `0x13`, page-zero restoration and `MDIO_PMA_SPEED_2_5G` (`0x2000`)
test; the RTL8226 match is rejected, because its PHY services are outside
the early copper port. Selection/read/restoration errors are propagated,
with restoration attempted after probe errors; upstream's boolean read-error
fallback is deliberately not used. `rtlgen_resume`'s 20 ms settling follows
generic power-up on admission and every resume. Exact 8211/B/C callbacks
retain their own sequences. No original donor bytes or archive hashes change.

`tests/host/net/test_r8169_sources.py` verifies original blobs, archive and
exact PHY batches and the full early tally field sequence/widths. Firmware units are preserved but not compiled: admitted `rtl_chip_infos`
entries have no firmware. MAC 11 LED registration is optional Linux class
glue; the adapter preserves board LED settings without exposing a control API. F6's existing contract defers WOL/offload/VLAN; EEPROM programming and
ethtool have no netif operation. These are explicit exclusions from the
platform control surface, not stubbed successful Linux calls.

Compiled source coverage is explicit: `net_r8169.c` adapts the applicable
`r8169_main.c` paths, descriptor/header definitions and the generic/8211/B/C
PHY services (and MAC 11/01 glue below); `net_r8169_phy.inc` preserves applicable configuration
batches from `r8169_phy_config.c`. The original Linux files are not compiled
unchanged. `r8169_firmware.c/.h` and `r8169_leds.c` have no reachable early
PCI firmware operation: the source oracle verifies firmware-free entries
and their exact PHY dispatch. LED class registration is optional platform glue.
Preserving these files alone does not satisfy a requirement to build all
upstream units; that literal continuation requirement remains outstanding.

The register/DMA model executes the production adapter
and shared netif layer, checking all seven admitted XIDs, state transitions, ordering,
traffic, ownership, failures and power replay. Host evidence does not qualify
PCI timing, PHY analogue behavior, cache coherence on a different platform,
or real-board suspend and traffic. Those require the lead's board runs.

## fx-netfix continuation: MAC 01 and MAC 11

The MAC 11 XID `300/7c8` is restored exactly from the v6.12 source comment.
The [upstream removal explanation](https://lists.openwall.net/netdev/2024/05/27/213)
identifies this as the first PCIe chip. The v6.12 PHY/start routines remain
the donor: page 1 register 22 OR 1, register 16=f41b, page zero; Config3
Beacon disabled; no PCI PLL/multiple-read, latency/cache-line or magic
register programming. MaxTxPacketSize=3f and CPlusCmd=0 with offload/VLAN
disabled. RX FIFO overflow schedules the existing bounded worker reset,
while PCIe SYSErr is ignored as upstream specifies. Tally offsets and
DMA/lifecycle paths are shared with earlier MACs.

PCIe configuration glue uses a bounded, cycle-checked endpoint capability
walk and 16-bit read/modify/write/readback for MSI control, Link Control
L1 disable and Device Control MRRS=4096. No adjacent status bits are written.
No upstream bridge is owned or changed by the NIC. Endpoint L1 disable
prevents L1 on this link; this replaces full Linux ASPM policy locally.
Preparation and the PHY/start sequence replay on platform resume. Firmware
LED programming is retained, replacing optional Linux LED class registration.
No new Linux-service stub returns fabricated success.

MAC 01/TBI is adapted from Linux **v2.6.20-rc7** `drivers/net/r8169.c`,
[blob 577babd4c9386559001b725e030f9b56b878a894](https://linux.googlesource.com/linux/kernel/git/torvalds/linux/+/refs/tags/v2.6.20-rc7/drivers/net/r8169.c).
This historical file was inspected online, not added to the v6.12 archive
or falsely represented by its hashes. MAC 01 skips vendor PHY batches and
the MAC 02/03 PLL bit. External PHYs at fixed PHYAR address use generic
Clause 22 negotiation without vendor page writes (except recognized Realtek
PHYs' own callbacks). TBI resets TBICSR with a 100 ms bound, then enables
and restarts negotiation. Link publication additionally waits for restart
to clear and negotiation to complete, reports 1000/full, and never touches
copper MDIO/power-down. Only zero XID hardware bits select MAC 01: the
historical unknown-chip fallback is deliberately absent. Common DMA, tally,
claim, IRQ, stop and retained-resource rules are unchanged.

## fx-netport original-unit historical restoration and native callbacks

The compiler recipe additionally verifies the separately pinned historical
source/license hashes. It restores a distinct `RTL_GIGA_MAC_VER_01` enum and
`RTL8169` chip-info record, and changes five early PCI switch ranges from
02–06 to 01–06 (wake configuration, RX configuration, checksum format, INTx
selection and jumbo ceiling). MAC 01 uses the original PCI MAC start with
PCIMulRW and no S-family PLL bit or vendor PHY batch. All original modern
active XID matches retain precedence. Two historical matches precede the
unknown entry: strict `{0xfc8,0x000,MAC_01}` and `{0x7c8,0x300,MAC_11}`.
The old historical unknown-chip catch-all is never restored. MAC 11 preserves
its v6.12 name `RTL8168b/8111b`; it is not renamed to an unproven 2004 part.

The generated `r8169_main.c` calls the private `nlc_r8169_admit` immediately
after decoding and before chip initialization. It refuses later versions,
refuses TBI outside MAC 01, and requires a valid endpoint PCIe capability for
MAC 11. Shared PCI services walk bounded, cycle-checked capability lists,
disable MSI/L1 on that endpoint, and implement checked request-size/control
writes without touching upstream bridges. The full unchanged PHY source is
copied beside the generated shared enum header, so both original units use
the same enum; its code bytes and firmware code bytes remain unchanged.

MAC 01 TBI uses explicit historical TBICSR reset/negotiation/link operations,
with no fabricated MII registers or copper MDIO. MAC 01 may bind a generic
external C22 PHY; other versions retain dedicated identity checks. The
Realtek generic ID uses v6.12's 2.5G exclusion, page restoration, actual-speed
sampling and 20 ms resume settle. Dedicated 8211/B/C operations remain.

The private wrapper supplies descriptor/metadata/hardware-ring guards and an
original reset/idle proof for native close/recovery. Hard IRQs preserve causes
for worker replay; original link/PHY processing stays in worker context.
SCd's mandatory VLAN stripping remains enabled, but the copied-frame service
drops tagged metadata before publishing it as native LAN. Original close/open
recovery runs at most once, after idle proof, within a 2 s deadline. Native
publication merges hardware/software errors monotonically. Failed proofs
retain all DMA ownership. Production selection/build replacement remains an
explicit integration gap; this section supersedes earlier statements that
MAC 01/11 and generic PHY original-unit coverage were still absent.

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

The non-B MAC 01 match is independently supported by the vendor's
[RTL8169 Rev. 1.21](https://www.iitg.ac.in/asahu/cs421/RealTek.pdf), section
6.8: HWVERID bits 30:26/23 are all zero for RTL8169. Section 6.19 documents
TBICSR behavior used by the historical TBI glue. The strict match rejects
reserved bit patterns instead of restoring upstream's unknown-ID fallback.
The original-2004-PCIe mapping is not established by these PCI documents;
MAC 11 retains its B-labelled name. DMA tally publication handles each field's
modular wrap and missed RX; a stuck dump retains the mapping and arena.

Resource services and the native claim path share the original MAC's first
MMIO selection (`rtl_init_one`); legacy PCI BAR1 and PCIe BAR2 both map their
actual claimed window. A 64-bit BAR needs a zero upper half, and invalid BARs
are refused before claims. This is private resource glue, not a donor patch.

The shared 64 KiB private-record limit charges rounded page allocations and
heap classes including headers, rather than payload bytes. Host coverage
checks exact exhaustion/refusal and cleanup without increasing the limit.
