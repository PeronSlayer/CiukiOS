# Linux v6.12 SATA sources

`upstream/` contains exact UTF-8 source files retrieved from the Linux v6.12
release tag in <https://github.com/torvalds/linux>. `UPSTREAM.json` pins every
file with SHA-256. Original SPDX identifiers, authors and copyright notices
remain in each source file. GPL version 2 is included at
`upstream/LICENSES/preferred/GPL-2.0`.

The runtime adapters are `src/kernel/drivers/sata_controller.c` and
`sata_native.c`. Their complete adaptation inventory, source links, interface
boundary and limitations are in `docs/design/sata-libata.md`. These files
adapt the donor's controller sequences to CiukiOS's block/resource services;
the snapshot does not import the Linux PCI, SCSI or module runtime.

The host packet oracle compiles the unmodified `sata_promise.h` helpers.
`tests/host/sata_sources_test.py` verifies every pin and compares the SiI and
Intel topology tables with the pinned donors. No vendored `.c` file is
included by another compiled `.c` file in this port.

Donor copyrights include Red Hat, Inc.; Jeff Garzik; Benjamin Herrenschmidt;
NVIDIA Corp.; Andrew Chew; Uwe Koziolek; Andrzej Krzysztofowicz; Andre Hedrick;
and the other contributors named in the original file headers, including
the HighPoint and SiS PATA authors. Retain those headers with redistribution.
