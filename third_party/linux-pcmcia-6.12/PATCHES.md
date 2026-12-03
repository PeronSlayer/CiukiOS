# Changes to upstream

None to any file here: every file is byte-identical to its upstream
(UPSTREAM.json). The places where the CiukiOS glue behaves differently from
the Linux kernel around these files are listed in
docs/design/pccard-cardbus.md sections 4-9 and 13 (a wake of a running
thread is kept, the CardBus window sizes are required rather than optional,
the system's space check stands in for x86's arch_remove_reservations and
the iomem/ioport trees of the rest of the kernel; round 2: serial_cs's 8250
core is the CiukiOS COM driver, pata_pcmcia's libata is a subset over the
CiukiOS ATA layer, pcnet_cs and 3c589_cs run in the network layer's Linux
environment over the port's client bridge, whose worker owns their
interrupt mask). Round 1's two other differences are gone in round 2:
probe_irq_on/probe_irq_mask now run Linux's ISA autoprobe, and a PCI-PCI
bridge on a CardBus card is configured.
