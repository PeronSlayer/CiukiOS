# SiS900 platform adaptations from Linux v6.12

The three vendored input files and source archive are unchanged. The
runtime port retains the complete Ethernet hardware paths requested by
fx-netsis900. It does not implement a generic Linux driver environment.

`net_sis900_phy.inc` copies the entire upstream PHY table and these routines:
`sis900_mii_probe`, `sis900_default_phy`, `sis900_set_capability`,
`read_eeprom`, `mdio_idle`, `mdio_reset`, `mdio_read`, `mdio_write`,
`sis900_reset_phy`, `sis630_set_eq`, `sis900_check_mode`, `sis900_set_mode`,
`sis900_auto_negotiate`, `sis900_read_mode`. Changes to those routines:

- `net_device` becomes netif; private lookup and register accesses use the
  existing CiukiOS callbacks. Linux logging becomes klog; optional debug
  logging is disabled. Carrier is private until netif publishes changes.
- MII allocation becomes an arena-resident array of at most 32 PHYs; remove
  the kmalloc failure/free branch. Clear each entry before filling it.
- Store the selected PHY in netif rather than Linux mii_if_info.
- The five-second PHY-link-reset wait uses a 64-bit millisecond deadline
  and the sleeping callback; timeout returns ETIMEDOUT instead of ETIME.
- The table sentinel explicitly initializes every field for -Werror.
- Serial delay retains the upstream register read flush and adds a bounded
  microsecond callback; failed delay/all-ones reads latch netif faults.
- VLAN support is disabled: the seam carries ordinary Ethernet frames.
  The original header is included unmodified; ring counts are locally
  overridden to eight RX/four TX after inclusion.

`net_sis900.c` adapts the remaining upstream hardware routines:

- PCI match preserves 1039:0900/7016 with any subsystem pair, adding the
  existing Ethernet-class check. Admission/PCI ownership is netif's.
- MAC acquisition preserves the revision dispatch, EEPROM signature,
  635 APC reload/filter read, 96x EEREQ/EEGNT/EEDONE and bounded 2000-step
  arbitration. Restore EEDONE even on failure. Invalid addresses are
  refused rather than generating Linux random MACs.
- 630E finds the same SiS 0008/0018 ISA bridges. Use the platform's sole
  CMOS accessor with its selector/NMI shadow, under a short IF=0 bridge
  transaction. Restore the exact original bridge byte, verifying enable
  and restoration. PCI writes are byte-wide and do not echo W1C status.
- Preserve host-bridge revision lookup for the 630 equalizer. Unknown
  bridge revision is 0xff instead of accidentally assuming A0.
- Open/probe/init/start are split at netif's mastering boundary. Get MAC,
  probe PHY, reset/equalizer, initialize rings and filter, set upstream
  initial 10-half EDB workaround, then configure negotiation. Reassert
  630ET software MII access after reset. IRQ enable follows registration.
- RX/TX rings use the exact three-word descriptor order, linked lists,
  ownership polarity and RX buffer size, with 8/4 fixed copied buffers.
  skb/DMA-map allocation/refill is replaced with the existing pinned arena.
  Add compiler DMA barriers and validate every CPU-consumed descriptor
  link, buffer address and received length before copying. Software pads
  short TX and strips RX FCS. Receive service returns one frame per call.
- TX completion uses netif's exact per-slot completion/statistics and
  deadlines. Reject explicit carrier/collision/defer errors and missing
  OK as errors as well as upstream ABORT/UNDERRUN/OWCOLL. Timeout uses
  netif quarantine instead of reusing descriptors without a stop proof.
  Detailed upstream error and collision counters remain private, preserved
  across suspend/resume; aggregate counters use the existing public layout.
- Reset preserves reset-complete ISR accumulation and revision backoff;
  add error returns and a bounded delay, and require command idle too.
  Stop disables engines, then proves idle via reset before ring retirement.
- INTx reads the read-to-clear ISR, masks and publishes pending bits only;
  thread service performs RX/TX work regardless of interrupt delivery.
  Bus errors quarantine; overflow and descriptor errors update counters.
  Restart an idle RX engine after overrun even without a completed packet.
- Link polling replaces the Linux timer: retain double status reads,
  PHY selection/isolation, internal reset/equalizer and RTL8201 mode
  handling. Wait for autonegotiation completion before publishing LAN up;
  synchronize MAC speed/duplex on every carrier sample. HOME retains the
  upstream 1 Mbps half-duplex mode. No forced-media API is added.
- Filtering preserves station address, broadcast, ALLMULTI, promiscuous
  and 128/256-bit hash selection and Ethernet CRC. The current seam has
  no multicast list callback, so default to upstream ALLMULTI; a private
  bounded-list entry point exercises selective filtering. Preserve filter
  state through the common retained-DMA suspend/resume lifecycle.
- Linux registration, module parameters, skb lifetime, IRQ registration,
  ethtool/ioctl and Linux timer glue are supplied/replaced by existing
  CiukiOS services. User-selectable MAC loopback, EEPROM dump and Wake-on-LAN
  ethtool controls are not exposed by this seam; they are not claimed.

The original `.c` is not textually included or linked. Runtime hardware
routines have internal linkage; only `net_sis900` and the private multicast
entry point are global. The report records an nm duplicate-symbol check.
