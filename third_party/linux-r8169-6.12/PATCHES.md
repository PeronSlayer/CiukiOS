# Linux v6.12 r8169 PCI source and CiukiOS adaptation

The files under `upstream/` are byte-for-byte original Linux v6.12 files,
including the complete MAC, PHY configuration and firmware units, plus the
Realtek PHY library driver. `COPYING` is the upstream GPL-2.0 license file.
Copyright notices remain in every source. `UPSTREAM.json` records original
paths, Git blob IDs, SHA-256 values and the source archive hash.
`linux-r8169-v6.12-source.tar.xz` is a deterministic **subset source archive**
of those exact bytes, with zero tar mtimes/UIDs; it is not represented as the
full Linux release tarball. No binary firmware is bundled: MAC 02–06 have
no firmware name in upstream `rtl_chip_infos`.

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
complete early PCI **base Ethernet path**, not the PCIe r8168/8125 paths or
a Linux module running unchanged. These are all adaptations:

| Linux input | CiukiOS replacement / difference |
| --- | --- |
| PCI IDs and `rtl8169_get_mac_version` | Realtek 8169/8167 only; exact five PCI XID masks/values. No rebadged cards, removed MAC 01, PCIe, TBI or unknown revision admission. |
| PCI driver registration, BAR1 MMIO, DMA APIs, skb/NAPI/netdevice | Existing exclusive netif admission/claims, BAR0 byte/word/dword port I/O, coherent x86 contiguous DMA, copied private frames, shared INTx and bounded worker. No Linux scheduler, skb or module symbols exported. |
| `rtl_hw_reset`, `r8169_mdio_read/write` | Same reset command, 100 x 100 us MAC reset bound, 20 x 25 us MDIO polls and mandatory 20 us spacing. Propagate write/read/delay failures instead of void writes/log-only waits. |
| `r8169_hw_phy_config` PCI cases | Every register/value and its order from the S (02/03), SCd (05), SCe (06) batches preserved verbatim in `net_r8169_phy.inc`. SB (04) uses paged write 2:1=90d0. Other PHY scripts are unbuilt, not applicable to admitted XIDs. |
| `rtl8169_init_phy`, PHY library | PCI latency/cache-line bytes, 0x82=1, Gigabyte 1458:e000 SC quirk, generic reset, copper abilities and restart autonegotiation. RESET includes ANRESTART; upstream 50 ms reset polls over 600 ms plus 1 ms settling replace the earlier 100 ms adapter cutoff. Capability/pause masks preserve the ANAR selector/unrelated bits and CTRL1000 master preferences; no CTRL1000 access without extended status. Page writes restore the previous page. Realtek vendor-generic PHY, 8211 autoneg quirk (after generic negotiation), 8211B suspend/resume and 8211C master workaround retained. No external-PHY scan (upstream bus exposes address 0). PHY IRQ service is replaced by MAC LinkChg plus periodic sampling. |
| `rtl_alloc_irq`, `rtl_hw_start_8169`, `rtl_hw_start`, `rtl_rar_set` | Config2.MSIEnable is cleared/read back with config registers unlocked, preserving the 66 MHz status bit before shared INTx use. Same PLL/multiple-read/write, SC magic/66 MHz distinction, no early TX, no interrupt mitigation, MAC high/low and PCI commits, descriptor high-before-low, start then RX/TX configuration. CPlusCmd disables checksum/DAC/interrupt-timer offloads; VLAN stripping is disabled except mandatory MAC 05 RxVlan (upstream SCd interrupt-loss workaround). 8 RX/4 TX descriptors replace 256/256. RxMaxSize/buffer bound 1536 replaces the Linux 16 KiB allocation (netif MTU 1500); jumbo disabled. Firmware MAC autoload read before reset, retained across resume and restored before enabling RX/TX. Invalid MAC is rejected by shared admission; no random replacement. |
| `rtl_set_rx_mode` | Exact all-multicast branch and explicit promiscuous bit. No multicast-list callback exists in the seam; no per-group hash API is fabricated. Error/runt acceptance remains off. |
| `rtl8169_start_xmit`, `rtl_tx`, `rtl_rx` | Private linear frame per TX descriptor, software zero-padding, OWN last, no checksum/TSO/scatter-gather/VLAN service. EOR ring wrap; validate DMA address/high half/options/EOR after ownership return, then lengths/fragments/error summary before RX copy; strip FCS. SCd permits only RxVlanTag plus the 16-bit tag in RX opts2: tagged payload is dropped without delivery/copy, and opts2 cleared before recycle. All other unexpected opts2 bits fail closed. Descriptor completion works without IRQ. TX error-summary bit 23 is also checked, corroborated by FreeBSD releng/14.2 `sys/dev/rl/if_rlreg.h` lines 674–686; no FreeBSD source is copied. Packet errors are dropped/recycled and counted. |
| interrupt, timeout/reset work | Mask/W1C/pending in shared INTx; worker handles descriptors and link resampling, enables RxOverflow monitoring as well as upstream early interrupt causes. `rtl_tx` completion reissues one TxPoll after partial burst retirement with still-owned TX, preserving the upstream lost-doorbell workaround; no completion or empty ring does not trigger a retry. `rtl_reset_work` cleanup/reset/ring/start replay runs under the existing worker mutex for timeout and SYSErr; PCI errors use exact 16-bit status W1C (`0xf900`), preserving command/status bits. DMA reuse follows verified reset/idle; outstanding TX is discarded/counts as dropped. Claims, allocation, generation and filtering are retained. A second recovery within one second, corrupt DMA, absence, failed PCI acknowledgement or unproved reset/start quarantines. No shared-bus reset, PCIe ASPM changes, extra task or panic path. |
| `rtl8169_do_counters`, counter offsets, `get_stats64` | Exact 64-byte early-chip tally prefix at aligned offset 512 of existing DMA; private state at 640, statically proven outside rings/buffers. High/commit/low/dump sequence, no CounterReset on 02–06. Initial/resume baseline follows RX enable; final snapshot precedes cleanup. Periodic once-per-second dumps finish asynchronously in the worker with a 10 ms deadline, replacing Linux's 1000 x 10 us busy wait; baseline/final waits keep that bound. Both tally address halves are verified before consuming DMA. Hardware TX errors and descriptor errors use their cumulative maximum; missed-RX deltas wrap at 16 bits and count drops/errors. Packet/byte/queue/IRQ/quarantine counters stay software-based. Full early tally snapshots remain private; no ethtool/statistics ABI is invented. Rebaseline after power loss preserves reported totals. |
| cleanup, suspend/resume, WOL/runtime PM | Close RX acceptance, mask/ack, StopReq/100 us, MAC reset, clear DMA bases, PHY power-down. Shared netif power barrier disables bus mastering, retains claims/DMA/IRQ identity; resume replays the complete init/start path and prior receive mode, clearing old TX. Shared power layer owns platform sleep/D0; no NIC-specific D3/runtime-PM/WOL/LED/ethtool/EEPROM-write API is added. |

Round 4 corrects PHY admission in the PHY-library row above: only the exact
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
exact PHY batches and the full early tally field sequence/widths. Firmware
and LED units are preserved but not compiled: the admitted `rtl_chip_infos`
entries have no firmware, and upstream probe only registers LEDs for MAC >
06. F6's existing contract defers WOL/offload/VLAN; EEPROM programming and
ethtool have no netif operation. These are explicit exclusions from the
platform control surface, not stubbed successful Linux calls.

Compiled source coverage is explicit: `net_r8169.c` adapts the applicable
`r8169_main.c` paths, descriptor/header definitions and the generic/8211/B/C
PHY services; `net_r8169_phy.inc` preserves all applicable configuration
batches from `r8169_phy_config.c`. The original Linux files are not compiled
unchanged. `r8169_firmware.c/.h` and `r8169_leds.c` have no reachable early
PCI operation: the source oracle verifies all five firmware-free chip
entries, their exact PHY dispatch and the LED probe's MAC > 06 guard.
Preserving these files alone does not satisfy a requirement to build all
upstream units; that literal continuation requirement remains outstanding.

The register/DMA model executes the production adapter
and shared netif layer, checking the five XIDs, state transitions, ordering,
traffic, ownership, failures and power replay. Host evidence does not qualify
PCI timing, PHY analogue behavior, cache coherence on a different platform,
or real-board suspend and traffic. Those require the lead's board runs.
