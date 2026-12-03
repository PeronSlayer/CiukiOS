# Linux v6.12 PC Card / CardBus donors for fx-cardbus

Complete, unchanged upstream files (docs/design/pccard-cardbus.md). Each
file's upstream path, tag, SHA-256 and Git blob are in `UPSTREAM.json`;
`src/kernel/drivers/pcmcia/build.py` refuses to build when one differs.

* `drivers/pcmcia/` and `include/pcmcia/`: the PC Card core and the yenta
  socket driver, compiled whole through `src/kernel/drivers/pcmcia/up_*.c`
  under the port's private Linux API.
* `include/uapi/linux/pci_regs.h`, `include/linux/pci_ids.h`: unchanged
  headers the units include.
* `drivers/pci/setup-bus.c`: `pci_setup_cardbus` and `pci_bus_size_cardbus`
  are cut out verbatim at build time; nothing else of the file is built.
* `drivers/net/ethernet/8390/pcnet_cs.c`, `drivers/net/ethernet/3com/3c589_cs.c`,
  `drivers/tty/serial/8250/serial_cs.c`, `drivers/ata/pata_pcmcia.c`: the
  16-bit client drivers, built whole since round 2: serial_cs and
  pata_pcmcia in the port (`src/kernel/drivers/pcmcia/up_*.c`), pcnet_cs and
  3c589_cs in the network layer (`src/kernel/drivers/netlinux/pcnet_cs.c`,
  `3c589_cs.c`).
* `drivers/pci/setup-bus.c`: since round 2 also the definitions cardbus.c's
  `cb_alloc` runs below a card (`build.py SETUP_BUS`), cut out verbatim.
* `firmware/cis/*.cis` and `firmware/cis/src/*.cis`: linux-firmware's
  replacement CIS files and their dump_cis sources (fetched 2026-11-29); the
  binaries are built into the kernel for `request_firmware`, both serve as
  real CIS dumps in the host tests.
* `pcmciautils/`: pcmciautils 018 `config/config.opts`, `src/startup.c`,
  `rules-*` (its `udev/` directory) and its COPYING (GPL-2.0), the user-space behaviour the
  CiukiOS glue reproduces.

Sources: https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git
(tag v6.12), https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git,
https://mirrors.edge.kernel.org/pub/linux/utils/kernel/pcmcia/pcmciautils-018.tar.xz
(sha256 57c27be8f04ef4d535bcfa988567316cc57659fe69068327486dab53791e6558).
