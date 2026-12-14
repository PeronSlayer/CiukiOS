# Changes to upstream

## Second review: generated setup-bus allocation-failure adaptation

The donor files remain byte-identical to `UPSTREAM.json`. The generated
`setup_bus_cardbus.inc` now has these explicit changes to Linux v6.12
`drivers/pci/setup-bus.c`, applied by exact, checked anchors in `build.py`:

* `pdev_sort_resources` returns `int`: tracker allocation failure returns
  `-ENOMEM` instead of calling `panic`; successful completion returns zero.
* `__dev_sort_resources` returns the sort status (zero for excluded devices).
* `pbus_assign_resources_sorted` returns `int`. On any sort failure it frees
  the entire temporary list, marks `pci_bus.pcl_assign_failed`, logs refusal,
  and returns `-ENOMEM` before assigning resources. Success returns zero.
* `__pci_bus_assign_resources` clears the marker for a new assignment attempt
  and returns immediately if sorting failed, before fixed resources, child
  assignment or bridge programming. The glue reports that bridge's affected
  subtree as unconfigured and withholds native/NDIS activation notifications.

No `cs.c`, `cardbus.c` or yenta donor changes: orderly Stop calls the existing
`cb_free` path in CiukiOS glue before queuing the upstream eject; surprise
removal retains the donor's order. Third review: `up_cs.c` adds a glue PM
callback using the donor's `__pcmcia_pm_op` and `socket_complete_resume`.
It marks the old PCI functions inside `skt_mutex`; removal notifications
suppress the unsafe-removal counter only for those functions. This replaces
the former socket-wide flag around the complete callback. No donor bytes
or generated cs.c expressions change.

The earlier "None" statement below refers to donor bytes, not this generated
adaptation.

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
