# fx-pirq: PCI interrupt steering ($PIR table, PIRQ router programming)

Directive `docs/directives/fx-pirq.md`, base upd13l (370c20f90). Written 2026-12-06.
The hardware logs are private (`legacy/local/physical/e500-2026-12-04/`); only record grammar is
quoted here. Host evidence only: no QEMU run and no hardware run belongs to this record.

## Facts before the change

- `src/kernel/core/pci_irq.c` (f1-71) was a read-only oracle. `pci_irq_routed` accepted a line only
  when the ELCR bit was level and an Intel PIIX/ICH link register already held the line, found by
  a QEMU slot rule, by fixed ICH3-M internal routes or by a `$PIR` entry. It never wrote a router,
  the ELCR or an Interrupt Line register, and it knew no router other than Intel's.
- `registry.c` `pci_scan` read the Interrupt Pin and Line (3Dh/3Ch) of type-0 headers only. A
  CardBus bridge (type 2) therefore had pin 0 and line 0 in the inventory on every machine, and
  `pcp_pci_irq` (`drivers/pcmcia/kernel_platform.c`) returned 0 for it whatever the firmware had
  routed. That alone produces yenta's `no PCI interrupts. Fish. Please report.` and
  `no PCI IRQ, CardBus support disabled for this socket`, the E500 records of 2026-12-04.
- The E500's `[net] driver=e100 ... irq=11 mode=poll ... reason=admission` is the oracle refusing
  the function's line 11. The log does not say which condition failed (no table entry, a link
  value outside 60h-63h, a link register that is not 11, or an edge ELCR bit); the E500's `$PIR`
  table has never been recorded.
- ACPI: `src/kernel/acpi/inventory.c` evaluates `_HID`, `_CRS`, `_DDC` and the battery, thermal and
  video methods. Nothing in the tree evaluates `_PRT` or a PCI interrupt link device (`PNP0C0F`:
  `_PRS`/`_SRS`); there is no ACPI interrupt-routing path to follow or to override. The SCI is
  taken as a PIC input whose ELCR bit the firmware set (`acpi/platform.c` `sci`).

## Sources

| Source | Version | Read from | Used for |
| --- | --- | --- | --- |
| Linux `arch/x86/pci/irq.c` | v6.12 | `third_party/linux-audioroute/upstream/arch/x86/pci/irq.c` (pinned by `UPSTREAM.json`, 1810 lines) | the whole algorithm: table search, router table, penalties, lookup |
| Linux `include/linux/pci_ids.h` | v6.12 | `third_party/linux-audioroute/upstream/include/linux/pci_ids.h` | the routers' vendor and device IDs |
| Linux `arch/x86/include/asm/pci_x86.h` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/include/asm/pci_x86.h> lines 74-107 | `struct irq_info`, `irq_routing_table`, `irt_routing_table` |
| Linux `drivers/pci/irq.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/irq.c> lines 93-140 | `pci_swizzle_interrupt_pin`: `(((pin - 1) + slot) % 4) + 1` |
| Linux `kernel/irq/manage.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/irq/manage.c> line 941 | `can_request_irq`: no action, or a shared action and a shared request |
| Linux `drivers/pci/probe.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/probe.c> lines 1540, 1981, 2036, 2051 | `pci_read_irq` for normal, PCI-PCI bridge and CardBus headers |
| Linux `arch/x86/kernel/acpi/boot.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/kernel/acpi/boot.c> line 647 | `acpi_register_gsi_pic`: level PCI IRQs go through `elcr_set_level_irq` too |
| Linux `drivers/pcmcia/yenta_socket.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/yenta_socket.c> lines 1194-1248 | `pci_enable_device`, then `socket->cb_irq = dev->irq`, then the poll fallback |
| Microsoft, PCI IRQ Routing Table Specification | 1.0, 27 February 1996 | <https://web.archive.org/web/20050906105729id_/http://www.microsoft.com/whdc/archive/pciirq.mspx> | the table and slot layouts, link and bitmap meaning |
| Intel 82371AB PIIX4 data sheet | 290562-001, April 1997 | <https://web.archive.org/web/20080218160203id_/http://download.intel.com/design/intarch/datashts/29056201.pdf> | PIRQRC[A:D] (4.1.10), ELCR1/ELCR2 (4.2.2.9-10), interrupt steering (8.6.8) |
| Microsoft KB 182604, Description of PCI Bus IRQ Steering | rev. 2.1 | <https://web.archive.org/web/20070205082434id_/http://support.microsoft.com:80/kb/182604> | the IRQ holder, "generally does not" change the BIOS's settings |
| Microsoft KB 182628, How to Disable PCI Bus IRQ Steering in Windows | rev. 1.0 | <https://web.archive.org/web/20041208015518id_/http://support.microsoft.com:80/kb/182628> | the order of table sources, the off switch |
| Windows 98 Resource Kit | book text in `build/rskt` | `wrkc24_1.htm` (Overview of Device Management), `wrkc24_4.htm` (Troubleshooting Device Management), `wrkc27_2.htm` (Troubleshooting Tools) | what Windows 98 changes and what it does not |

What each source says, as far as the implementation depends on it:

- **Routing table specification.** The table is found "by searching the system memory from F0000h
  to FFFFFh at every 16-byte boundary for the PCI IRQ routing signature ("$PIR")"; version "must
  be 1.0"; "the entire structure's checksum must be 0". Header: signature 0, version 4, size 6,
  router bus 8, router DevFunc 9, PCI-exclusive IRQs 10, compatible router (vendor, device) 12,
  miniport data 16, reserved 20, checksum 31; 16-byte slot entries from 32: bus 0, device (upper
  five bits) 1, link and bitmap for INTA#-INTD# at 2/3, 5/6, 8/9, 11/12, slot number 14. A link
  value of zero "means this interrupt pin is not connected"; "the non-zero link values are
  specific to a chip set". PCI-exclusive IRQs: "which IRQs are devoted exclusively for PCI
  usage". A compatible router "uses the same method for mapping PIRQn# links to IRQs, and uses the
  same method for controlling the edge/level triggering of IRQs". The table "only needs to
  describe the routing of the bridge's INTn# lines" for devices behind a PCI-to-PCI bridge.
  The specification says the size "must be larger than 32"; Linux accepts 32 (no entries), and so
  does this implementation. Its prose puts the compatible router at "bytes 10 and 11"; its own
  table and Linux put it at offset 12.
- **PIIX4.** PIRQRC[A:D] at 60h-63h of function 0, default 80h: bit 7 "Interrupt Routing Enable.
  0=Enable; 1=Disable", bits 6:4 "Reserved. Read as 0s", bits 3:0 the IRQ, with 0, 1, 2, 8 and 13
  reserved. "The IRQ that is selected through bits [3:0] must be set to level sensitive mode in
  the corresponding ELCR Register." ELCR1 4D0h bits 2:0 and ELCR2 4D1h bits 0 and 5 "Reserved.
  Must be 0." 8.6.8: "the selected IRQ can no longer be used by an ISA device".
- **Windows 98.** Resource Kit: "the BIOS provides the PCI IRQ Steering Table for PCI devices.
  With the information from the PCI IRQ Steering Table, Windows 98 can reassign PCI device
  resource requirements dynamically, if necessary"; "Windows 98 can manipulate only the ISA IRQ
  that is mapped to a particular PCI INT#. It cannot alter the link value"; a failure "might [be]
  a problem with IRQ steering in your BIOS ... try turning off IRQ steering ... Windows 98 will no
  longer dynamically allocate interrupts but will instead rely on your BIOS to do so". KB 182604:
  "When IRQ steering is enabled the BIOS still assigns IRQs to PCI devices and, even though
  Windows can change these settings, it generally does not"; "An IRQ Holder for PCI Steering
  indicates that an IRQ has been programmed to PCI mode and is unavailable for ISA devices, even
  if no PCI devices are currently using the IRQ". KB 182628: the table sources in order are the
  ACPI BIOS, the MS specification table (`$PIR`), the protected-mode and the real-mode PCI BIOS 2.1
  calls.
- **Linux.** `pirq_find_routing_table` scans F0000h-FFFFFh for `$PIR` at 16-byte steps, then for
  AMI's `$IRT` at every byte; `pirq_find_router` asks each vendor's probe first with the table's
  compatible router, then with the router device's own ID, at the table's router address, or at
  every device when the table names no vendor; `pcibios_irq_init` adds 100 to the penalty of every
  IRQ outside a non-empty exclusive list; `pcibios_fixup_irqs` ignores lines of 16 and above,
  clears the ISA penalty of an IRQ a PCI device already uses and counts one per device;
  `pcibios_lookup_irq` reads the link and bitmap of the device's slot (through bridges by
  swizzling), keeps what the router already routes ("found"), else programs the device's line or,
  without one, the bitmap's IRQ with the lowest penalty that `can_request_irq` accepts
  ("assigned"), never for a VGA class device, accepts a link of F0h-FFh as fixed ("hardcoded"),
  takes the single IRQ of a one-bit bitmap when the router cannot be read ("guessed"), sets the IRQ
  level-triggered in the ELCR, and gives the IRQ to every device on the same link whose line is
  empty or equal ("IRQ routing conflict: have IRQ %d, want IRQ %d" otherwise: the device keeps
  its line).

## Decisions

1. **The algorithm is Linux v6.12's**, with every router of its `pirq_routers` table: Intel
   PIIX/ICH (60h-63h, 68h-6Bh; all the device IDs of `intel_router_probe`, not on a 440GX),
   82374 ESC behind the 82375 PCEB, 82426EX IB; ALi M1533/M1563 and M1487 (FinALi); ITE 8330G;
   VIA 82C586, 82C596, 82C686, 8231, 8233A, 8235, 8237 with the three Asus workarounds; OPTi
   82C700; SiS 85C503 and 85C497; Cyrix 5520; VLSI 82C534; ServerWorks OSB4/CSB5; AMD 756, 766,
   768; PicoPower PT86C523. The table's compatible-router entry selects the method first.
2. **Routing runs once at boot for every function with an interrupt pin** (`pci_irq_init`, called
   from `main.c` after `registry_init`), which is Linux with `pci=routeirq` ("Routing PCI
   interrupts for all devices"), not at `pci_enable_device`. Reason: every CiukiOS driver copies
   the line from the registry inventory before it starts, several before they call
   `pci_irq_routed` (`sata_native.c`, `com.c`), and Device Manager shows the inventory.
3. **The Interrupt Line register (3Ch) and the inventory take the routed IRQ** when the function
   had no valid line (the directive). Linux keeps `dev->irq` in memory and writes 3Ch only for the
   internal devices of a VIA south bridge, which route by that register (`quirk_via_vlink`);
   writing it for every function covers that case too. A function that has a line keeps it, also
   when its link routes elsewhere (Linux's conflict rule); the record says `route=conflict`.
4. **`can_request_irq`** is the registry's exclusive IRQ claims present at that point (timer,
   cascade, the logger's UART) and the compatibility-mode IDE channels of the inventory (IRQ 14
   for programming-interface bit 0 clear, 15 for bit 2 clear). The other legacy users are covered
   only by Linux's static penalties (3, 4, 6, 7, 12: 1000; 13, 14, 15: 100000).
5. **IRQ 0, 1, 2, 8 and 13 are never assigned and never made level-triggered** (PIIX4 4.1.10 and
   4.2.2.9-10; the same set `irq_chain_add` refuses). A router that reads back one of them is
   recorded (`reason=reserved_irq`) and left alone. Linux excludes 0-2 by `pcibios_irq_mask` and
   relies on `can_request_irq` for 8 and 13.
6. **The registry holds every steered line** with a shareable claim of owner `pci-steering`
   (Windows 98's IRQ Holder for PCI Steering): PCI drivers add their shared claims beside it, an
   exclusive ISA claim of the line is refused, and the PC Card port's ISA autoprobe
   (`pcp_irq_probe_lines`) no longer offers the line to a 16-bit card. A line an exclusive owner
   already has is not claimed (`claim=exclusive_owner`). Device Manager shows one row,
   "IRQ holder for PCI steering", with the lines.
7. **Safe mode writes nothing**: no router, ELCR or 3Ch write. A link the firmware routed still
   gives its IRQ to a function without a line, in the inventory only. This is the "Use IRQ
   Steering" check box of Windows 98 cleared.
8. **`pci_irq_routed` is no longer an oracle** (directive item 3). It is true for a function with
   a pin, a line a PCI link can take and INTx not disabled; a CardBus card's function goes through
   its bridge as before. The drivers' own functional tests (yenta's `yenta_probe_cb_irq`, the
   network worker's missed-interrupt detection) decide the fallback, as today.
9. **`pci_scan` reads 3Ch/3Dh for PCI-PCI and CardBus bridge headers too**, as Linux
   `pci_read_irq`.

Not changed: `drivers/audio_pci.c` and `drivers/ac97.c` keep their own read-only route proofs
(fx-audioroute); they read the router live, so they see a link this boot programmed.

## Records

All at boot, in this order, bounded by the table and the inventory (at most 3 + 33 + 32 lines):

```
[pirq] table=$PIR addr=fdf80 version=0100 bytes=96 entries=4 exclusive=0000 compatible=8086:7110 router_at=00:07.0 miniport=00000000
[pirq] router=PIIX/ICH at=00:07.0 id=8086:7110 steering=on elcr=0800
[pirq] entry=0 dev=00:04.0 slot=0 a=60/0e20 b=61/0e20 c=00/0e20 d=00/0e20
[pirq] fn=00:04.0 id=104c:ac1b class=0607 pin=A entry=00:04/A link=60 mask=0e20 firmware_line=255 readback=0 route=programmed irq=5 wanted=0 reason=ok mask_mismatch=0 claim=held
[pirq] done kept=1 programmed=3 other=1 unrouted=0 writes=7 held=0a20 elcr=0800->0a20
```

(The values are those of the host test's E500 model, not of the machine.)

- `table=none` when there is no valid table; `table=$IRT` for a converted AMI table.
- `router=none` with the address the table names when no handler accepts the device.
- `entry=`: one line per table entry, the first 32; `entries_omitted=N` after them.
- `fn=`: one line per function with a pin. `pin` is the function's, `entry=bus:dev/pin` the table
  entry and pin after swizzling, `firmware_line` the 3Ch value at enumeration, `readback` the
  router's answer for the link before any write, `route` one of `kept`, `programmed`, `hardcoded`,
  `guessed`, `firmware` (the firmware's line, no table route), `conflict` (`irq` is the line kept,
  `wanted` the link's IRQ), `none`; `reason` one of `ok`, `no_pin`, `no_table`, `no_entry`,
  `not_connected`, `no_router`, `no_irq`, `vga_not_assigned`, `safe_mode`, `reserved_irq`;
  `mask_mismatch=1` when the firmware's line is not in the link's bitmap; `claim` one of `held`,
  `none`, `exclusive_owner`, `refused`.
- `done`: the counts, the number of hardware writes, the held lines and the ELCR before and after.

The schema table (`apps/hwreport/log_schema.inc`) carries the tag with every string value as an
enumeration.

## Host evidence

`tests/host/pci_irq_test.c` runs the production file against a model of the BIOS area,
configuration mechanism #1, the ELCR, the routers' own ports and the registry, and counts every
write:

- The E500 shape (PIIX4, both CardBus links unrouted and without a line, the e100 with line 11 on
  an unrouted link, USB routed, the display behind the AGP bridge): the links are programmed, the
  ELCR bits set, USB kept, the conflict of the display recorded, three lines held; a second run
  writes nothing; Safe mode writes nothing.
- ICH2 with PIRQE-H and a device listed on the hub bridge's bus; reserved bits; the 440GX
  exclusion.
- VIA 686 (every link, programmed and kept), 586, the 686-reported-as-586 workaround and a
  compatible-router-only match; SiS 85C503 (both link forms, the USB link's bit 6) and 85C497;
  ALi M1533 with its IRQ map and a reserved readback; AMD 756/766/768; ITE, OPTi, Cyrix, VLSI,
  82426EX, 82374 ESC, FinALi, ServerWorks, PicoPower; a table without a router vendor; an absent
  or unknown router; guessed and hardcoded links; the VGA rule.
- A docking station: devices behind one and two PCI-PCI bridges whose only table entry is the
  dock bridge's slot; a CardBus card's function through its bridge.
- A bad checksum, a wrong version, an absent table, a table off the 16-byte grid, a size that is
  not a multiple of 16 or runs past FFFFFh, an empty table, `$IRT`.
- ISA: the UART's exclusive line, the legacy penalties, the IDE lines, IRQ 8 and 13, the
  exclusive list, two unrouted links spread over two IRQs, a line/link conflict, a line outside the
  bitmap, a kept route on an edge line, a kept route on an exclusively owned line.
- Kept bit for bit: models of QEMU's PIIX3 and PIIX4 as SeaBIOS leaves them and of the T23
  (ICH3-M, every link on 11): no router write, no ELCR write; the only write on the T23 model is
  the Interrupt Line of the compatibility-mode IDE function, which has a pin and no line. 2000
  generated machines whose firmware routed every link: no write of any kind.

`tests/host/devices_test.c` holds two lines for `pci-steering` and finds one ready Device Manager
row, "IRQ holder for PCI steering", with both.

These machine models are built from public register layouts; the real tables of the T23 and the
E500 are not in the tree. The first boot of each gives them (`[pirq] entry=` records).

## What the hardware boot must show

- E500: `[pirq] table=` and every `entry=` (the table has never been seen); for `00:04.0` and
  `00:04.1` a `route=programmed` or `route=kept` with an IRQ, then yenta's own result
  (`PCI irq N` instead of `PCI irq 0`); for the e100 its `route=` and `[net] ... mode=irq`.
- T23: `programmed=0` in `[pirq] done`, the ELCR unchanged (`elcr=X->X`), every `fn=` line
  `route=kept` (or `firmware`) with `irq` equal to `firmware_line`. `writes=` counts Interrupt
  Line writes of functions that had a pin and no line; each shows as `firmware_line=255` (or 0)
  with `route=kept`. The CardBus bridges now have a line, so the PC Card port uses the PCI
  interrupt where it polled.

## Statements this record supersedes

`pci_irq_routed` is described as a "firmware-proven level route" (PIRQ plus ELCR) in
`docs/design/mesa-drm-port.md`, `docs/design/gpu-platform-complete.md`,
`docs/design/pccard-cardbus.md` and in comments of the DRM, DRI1 and PC Card callers. Since this
change it means "the function has a usable line" (decision 8); those callers' fallbacks are
unchanged.
