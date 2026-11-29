# Changes to upstream

None to any file here: every file is byte-identical to its upstream
(UPSTREAM.json). The places where the CiukiOS glue behaves differently from
the Linux kernel around these files are listed in
docs/design/pccard-cardbus.md sections 4-7 (probe_irq_on offers no ISA line,
a wake of a running thread is kept, the CardBus window sizes are required
rather than optional, a PCI-PCI bridge on a CardBus card is not configured,
the system's space check stands in for x86's arch_remove_reservations and
the iomem/ioport trees of the rest of the kernel).
