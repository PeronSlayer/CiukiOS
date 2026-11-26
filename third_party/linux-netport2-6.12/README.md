# Linux v6.12 network units for fx-netport2

All 16 donor files are complete, unchanged Linux v6.12 files. Each byte length
and Git blob ID was checked against the v6.12 GitHub contents API, in addition
to the SHA-256 recorded in `UPSTREAM.json`. All requested ISA drivers remain
in v6.12, so no older release was selected.

The complete 8139cp, natsemi, epic100, via-velocity, b44, skge, sky2, 3c509, 3c515 and ne/lib8390 units are
compiled through private wrappers in `src/kernel/drivers/netlinux/`.
`prepare_remaining.py` verifies immutable donors and generates the explicit
platform changes listed in `PATCHES.md`. Ring storage stays within the
existing seven-page native DMA arena. No firmware is required by these
units. Linux platform/Device Tree and Linux PM callbacks are not exposed by
the PCI-only Velocity wrapper; native power ownership uses stop/reprobe.

ISA clients use the shared existing Linux ISA PnP inventory. The common
native owner leases the primary port/IRQ before configuration. 3c515 also
leases both decoded aliases and an ISA cascade channel. PIO, fragment DMA
and descriptor DMA use the complete donor algorithms. The same seven-page
arena prefers the existing 24-bit allocator; failure falls back to NORMAL
memory and PIO at runtime. No memory ceiling or image variant is added.
Descriptor arrays are borrowed coherent storage, and SKB bus addresses are
checked arena mappings, never casts of CPU pointers. NE2000 uses its own card RAM and PIO remote DMA, not host DMA.
No broad unleased ISA, EISA or legacy contention scan is invoked. Native power
ownership retains leases and reprobes after stop. Unknown link status is
reported where the donor intentionally has no PHY sensor.

Original notices and grants remain in every donor; `NOTICE.txt` lists origin
links and retained opening notices. `GPL-2.0` accompanies them. The deterministic
selected-source archive is not a complete Linux release or an upstream release
archive. No firmware payload is included.

BCM4401 uses a private bounded PCI-hosted SSB bridge. Its reset, core-window,
ROM CRC, routing and PCI workaround sequences follow the Linux SSB services
linked in docs/design/netport2-linux-units.md. The seven-page DMA allocation
is retained: two aligned ring pages, one filter/descriptor reserve page, and
four pages containing eight frame buffers. Four RX and three TX may be pending.
SPROM revisions 1/2, integrated PHY and a C22 external PHY are modeled. No
BCM47xx SoC, PCIe SSB, switch pseudo-PHY or invalid-CRC fallback is advertised.

Marvell ports share one physical DMA/IRQ owner, publishing up to two separate
copied-frame endpoints within the existing NETIF_MAX. Skge models cover Yukon,
Yukon-Lite and Yukon-LP; Genesis is not selected. Sky2 models cover Yukon-XL,
Yukon-EC and Yukon-EX, including its shared status ring. Other sky2 donor chip
variants lack separate model evidence. Native timeout or independent donor
restart requests retain resources under the fault owner; they cannot bypass
the shared stop proof. D-Link 1186:4302 stays with r8169, following upstream
skge correction d01103fdcb871fd83fd06ef5803d576507c6a801.
