# fx-pirq: PCI interrupt steering ($PIR table, PIRQ router programming)

Directive `docs/directives/fx-pirq.md`, base upd13l (370c20f90). Written 2026-12-06; round 2 (the
independent review's findings F1-F9 on commit 2cf530caf) added the same day and marked "round 2";
round 3 (the second review's findings N1-N6 on commit 0a3dd194a) likewise, marked "round 3".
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
| Linux `drivers/acpi/pci_link.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/acpi/pci_link.c> lines 425-449, 825-832 | round 2: `acpi_isa_irq_penalty` (the typical ISA IRQs), `acpi_penalize_isa_irq` |
| Linux `arch/x86/pci/common.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/pci/common.c> lines 691-701 | round 2: `pcibios_enable_device` calls `pcibios_enable_irq` (the re-route when a driver re-enables its device) |
| Linux `arch/x86/kernel/i8259.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/kernel/i8259.c> lines 236-258 | round 2: `save_ELCR`/`restore_ELCR` in `i8259A_suspend`/`i8259A_resume` |
| Linux `drivers/pci/pci.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/pci.c>, functions `pci_restore_state`, `pci_restore_config_space`, `pci_restore_config_space_range` (text read on 2026-12-06; no line numbers taken) | round 3: every resume restores configuration dwords 0-15, so 3Ch, for normal, bridge and CardBus headers |
| Linux `drivers/pci/quirks.c` | v6.12 | <https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/quirks.c>, function `quirk_via_vlink` and its `DECLARE_PCI_FIXUP_ENABLE(PCI_VENDOR_ID_VIA, PCI_ANY_ID, quirk_via_vlink)` (text read on 2026-12-06; no line numbers taken) | round 3: a VIA south bridge's internal devices route by 3Ch; Linux rewrites it at every `pci_enable_device` |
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
  takes the single IRQ of a one-bit bitmap when the link is left unrouted ("guessed"; for
  CiukiOS's narrower use see decision 17), sets the IRQ
  level-triggered in the ELCR, and gives the IRQ to every device on the same link whose line is
  empty or equal ("IRQ routing conflict: have IRQ %d, want IRQ %d" otherwise: the device keeps
  its line).
- **Linux, round 2.** `irq.c:1682`: the boot loop over every device ("Routing PCI interrupts for
  all devices because "pci=routeirq" specified") runs only `if (io_apic_assign_pci_irqs &&
  pci_routeirq)`. In PIC mode Linux routes a device when its driver calls `pci_enable_device`
  (`pirq_enable_irq`, `irq.c:1719`: `pcibios_lookup_irq(dev, 1)`). `irq.c:1709`
  `pcibios_penalize_isa_irq(irq, active)` adds 1000 for an active ISA IRQ and 100 for a possible
  one; the ISA PnP, PnP BIOS and ACPI resource code call it before drivers enable PCI devices.
  `pci_link.c:431` `acpi_isa_irq_penalty`: `PIRQ_PENALTY_ISA_TYPICAL` for "IRQ3 serial", "IRQ4
  serial", "IRQ5 sometimes SoundBlaster", "IRQ6", "IRQ7 parallel, spurious", "IRQ8 rtc, sometimes";
  0 for 9, 10, 11; `PIRQ_PENALTY_ISA_USED` for "IRQ12 mouse", "IRQ13 fpe, sometimes", "IRQ14
  ide0", "IRQ15 ide1". `irq.c`'s own table has 1000 for 3, 4, 6, 7, 12 and 0 for 5.
- **Linux, round 3.** `irq.c:45-48`: `pirq_penalty` is 0 for IRQ 5. `irq.c:1662-1668`: with a
  non-empty exclusive list only the IRQs outside it get +100; nothing is cleared. `irq.c:1467-1474`:
  the bitmap choice is the first IRQ with the lowest penalty that `can_request_irq` accepts.
  `irq.c:1489-1490`: "assigned" needs `(dev->class >> 8) != PCI_CLASS_DISPLAY_VGA`; a display
  function's own line never programs a link, but the loop after it gives every device on the link
  the IRQ another device's lookup found or assigned (`dev2->irq = irq`). `pci.c`
  `pci_restore_config_space` restores dwords 10-15, 4-9 and 0-3 of a normal header, 12-15, 9-11
  and 0-8 of a bridge header and 0-15 of any other (CardBus), each only where the register
  differs from the saved value; `pci_restore_state` calls it. `quirks.c` `quirk_via_vlink`: "This
  is an internal VLink device on a PIC interrupt. The BIOS ought to have set this but may not
  have, so we redo it", then `pci_write_config_byte(dev, PCI_INTERRUPT_LINE, new_irq)` when the
  register differs from `dev->irq`; it is an enable fixup, so it runs again when a driver
  re-enables its device after a resume.

## Decisions

1. **The algorithm is Linux v6.12's**, with every router of its `pirq_routers` table: Intel
   PIIX/ICH (60h-63h, 68h-6Bh; all the device IDs of `intel_router_probe`, not on a 440GX),
   82374 ESC behind the 82375 PCEB, 82426EX IB; ALi M1533/M1563 and M1487 (FinALi); ITE 8330G;
   VIA 82C586, 82C596, 82C686, 8231, 8233A, 8235, 8237 with the three Asus workarounds; OPTi
   82C700; SiS 85C503 and 85C497; Cyrix 5520; VLSI 82C534; ServerWorks OSB4/CSB5; AMD 756, 766,
   768; PicoPower PT86C523. The table's compatible-router entry selects the method first.
2. **Routing runs once at boot for every function with an interrupt pin** (`pci_irq_init`, called
   from `main.c` after `registry_init`). This is a CiukiOS choice, not a Linux mode: in PIC mode
   Linux routes at `pci_enable_device`, and its boot loop over all devices exists only under the
   I/O APIC with `pci=routeirq` (`irq.c:1682`; round 2 corrects the earlier wording). Reason: every
   CiukiOS driver copies the line from the registry inventory before it starts, several before
   they call `pci_irq_routed` (`sata_native.c`, `com.c`), and Device Manager shows the inventory.
   Consequence: more links are programmed than under Linux (also those of functions no driver
   claims), which is why decisions 10-12 are stricter than Linux about legacy IRQs.
3. **The Interrupt Line register (3Ch) and the inventory take the routed IRQ** when the function
   had no valid line (the directive), except a compatibility-mode IDE function (decision 13). Linux keeps `dev->irq` in memory and writes 3Ch only for the
   internal devices of a VIA south bridge, which route by that register (`quirk_via_vlink`);
   writing it for every function covers that case too. A function that has a line keeps it, also
   when its link routes elsewhere (Linux's conflict rule); the record says `route=conflict`.
4. **`can_request_irq`** (`pirq_can_request`) is the registry's exclusive IRQ claims present at
   that point (timer, cascade, the logger's UART) and the legacy owners of decision 10
   (`pirq_legacy_owned`). The other legacy users are covered by penalties (decision 11).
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
7. **Safe mode only records** (round 2, F6): no router, ELCR or 3Ch write, no inventory change, no
   `pci-steering` holder, no guessed line, nothing on resume. The `fn=` records still say what the
   table and the router give: a function the firmware left without a line shows `route=none
   irq=0 wanted=N reason=safe_mode`, `wanted` being the IRQ its link has or steering would have
   programmed. This is the "Use IRQ Steering" check box of Windows 98 cleared: "Windows 98 will no
   longer dynamically allocate interrupts but will instead rely on your BIOS to do so".
   **Round 3 (N6): the Safe mode records are a dry run.** The choice made for an unrouted link is
   remembered (in memory only) and the penalties count as on a boot with steering, so `wanted` is
   that boot's IRQ for every link: two unrouted links show 9 and 10, where round 2 showed 9
   twice. A function with a line on a link another function would have routed elsewhere shows
   `route=firmware irq=<its line> wanted=<the link's> reason=safe_mode` (not `conflict`: the link
   is not routed). A refusal shows `reason=legacy_owner` as on a boot with steering. The dry run
   assumes the router accepts the write.
8. **`pci_irq_routed` is no longer an oracle** (directive item 3). It is true for a function with
   a pin, a line a PCI link can take and INTx not disabled; a CardBus card's function goes through
   its bridge as before. The drivers' own functional tests (yenta's `yenta_probe_cb_irq`, the
   network worker's missed-interrupt detection) decide the fallback, as today.
   **Round 3 (N6): a legacy owner's line (decision 10) is not a usable line.** Before, the driver
   of a function the firmware left on 12, 14 or 15 tried a shared claim and was refused only
   because input and ATA start first (`init.c`); now the answer does not depend on that order.
   The outcome is the same as before this work: a driver that can poll polls. **Round 4 (R2): a
   native-mode or add-in IDE/SATA controller cannot poll.** `drivers/ata_chipset.c:38-40` returns
   `-FS_EOPNOTSUPP` for a native channel whose function `pci_irq_routed` refuses and
   `drivers/sata_native.c:170-171` marks the controller failed, so its disks are missing. Before this work
   the same controller's shareable claim was refused because the owner starts first
   (`init.c`, `ata.c:2592`), and the channel was quarantined: not a regression. The likely case is
   a desktop without a PS/2 mouse whose BIOS routed the disk controller's link to IRQ 12. On the
   hardware, a `class=01xx` function with `reason=legacy_owner` means that controller's disks are
   missing; the remedy (i8042 not owning IRQ 12 when no auxiliary device answers) is outside this
   work.
9. **`pci_scan` reads 3Ch/3Dh for PCI-PCI and CardBus bridge headers too**, as Linux
   `pci_read_irq`.

10. **An IRQ of an exclusive legacy owner is never steered** (round 2, F1 and F2). Linux programs
    a link with the device's own line and adopts whatever a link reads back, also 12, 14 or 15, and
    survives because its i8042 and IDE handlers share or fail alone. CiukiOS's owners do not:
    - `i8042.c` `acquire()` and `biosvm.c` `claim_input()` take IRQ 1 and 12 as one transaction and
      refuse any other reservation on them; the controller then fails whole, keyboard included.
      **IRQ 12 is never a PCI IRQ.**
    - `ata.c` `claim_channel()` claims the IRQ of a compatibility-mode channel exclusively and
      quarantines the channel when the claim fails; with no IDE function in the inventory it probes
      the ISA channels on 14 and 15. **IRQ 14 (15) is a PCI IRQ only on evidence**: at least one IDE
      function (class 01/01) and every one with the primary (secondary) channel in native mode.
    - an exclusive registry claim (timer, cascade, the logger's UART).
    - **round 3 (N1): the IRQ of a legacy COM port the BIOS data area lists** (40:00h; 3F8h/3E8h:
      4, 2F8h/2E8h: 3, the mapping of `com.c` `com_bda_discover`). `com.c` `reserve_route()` claims
      it exclusively as `com-isa` and the port fails when the claim is refused. Round 2 only
      penalised it, so a link that read back 4, a function's stale line 4 or a bitmap of 3 and 4
      alone still took the IRQ, made it level and held it. A BIOS lists a port only when it is
      enabled, so a PCI route on its IRQ is a firmware inconsistency; the PCI function keeps its
      line and polls, as before this work. The record field `legacy_isa=` is their bitmap.

    For such an IRQ: an unrouted link is not programmed with it (not from the bitmap, not from the
    function's own line); a link that reads it back is not adopted (no ELCR write, the IRQ is not
    given to functions without a line); no `pci-steering` holder; no 3Ch write. The function keeps
    the line the firmware gave it and its record says `reason=legacy_owner wanted=N`. A PCI driver
    on such a line shares or polls exactly as before this work; a native or add-in disk controller
    is unusable, as before (decision 8, round 4).
11. **IRQ 5 has the typical-ISA penalty** (round 2, F3; the BDA's COM ports, penalised in round 2,
    are legacy owners since round 3, decision 10).
    Steering runs right after `registry_init`, before any ISA device is known: ISA PnP isolation
    (`drivers/audiomore/isapnp.c`, `drivers/netlinux/isa.c`) and the ACPI `_CRS` inventory start
    with the drivers, so their IRQs cannot be fed in yet. Linux has those scans behind it when a
    driver enables a PCI device. Until CiukiOS does:
    - the static table gives IRQ 5 the 1000 that `irq.c` gives 3, 4, 6, 7, following
      `pci_link.c`'s class for it ("IRQ5 sometimes SoundBlaster"). 9, 10 and 11 are chosen first;
      a PCI function the firmware put on 5 clears the penalty (Linux `pcibios_fixup_irqs`). The
      other IRQs `pci_link.c` lists need no change: 3, 4, 6, 7 already carry 1000; 8 and 13 are
      never PCI IRQs (decision 5); 12, 14, 15 fall under decision 10;
    - the legacy owners known at boot are fed in: the COM ports of the BIOS data area (40:00h),
      with the IRQs `com.c` `com_bda_discover` gives them (3F8h/3E8h: 4; 2F8h/2E8h: 3). Round 2
      added 1000 as Linux `pirq_penalize_isa_irq(irq, 1)`; round 3 refuses them (decision 10). The
      BDA's LPT ports carry no IRQ in `lpt.c`; the floppy controller's 6 and the parallel port's 7
      keep the static 1000;
    - **round 3 (N3): the table's PCI-exclusive list outranks the typical-ISA guess for IRQ 5.**
      The list is the firmware's statement of the IRQs without an ISA user. When it names 5, IRQ
      5's penalty is 0, as in `irq.c`'s own table, and steering chooses what Linux chooses (with
      `exclusive=0020h`: 5; round 2 chose 9 and 10). The penalties Linux itself keeps for a listed
      IRQ (1000 for 3, 4, 6, 7, 12) stay, so a list that names 3 or 7 does not put them before 9.

    What remains uncovered is a jumpered or PnP ISA card on 9, 10 or 11, as under Linux without
    `pci=irqmask` or a BIOS "reserved for legacy ISA" setting (which shows in the table's bitmaps
    and exclusive list). Feeding the ISA PnP and ACPI resources before steering is a follow-up.
12. **The bridge walk stops at the root bus** (round 2, F4): bus 0 has no parent bridge, and a
    bridge counts as the parent of a bus only when that bus is above the bridge's own. An
    unnumbered CardBus bridge (secondary bus 0) no longer lends its table entry to a bus-0
    function without one.
13. **A compatibility-mode IDE function is not steered** (round 2, F7): class 01/01 with both
    channels in compatibility mode (programming interface bits 0 and 2 clear). Its channels
    interrupt on 14 and 15 and `ata.c` reads the PCI line only for a native-mode channel. No link is
    programmed for it, it takes no IRQ from its link, and its 3Ch and inventory line stay. Its
    record says `reason=compat_ide`, with `wanted=N` when its link is routed. A function with a
    native-mode channel is steered like any other.
14. **A function without a line takes a sibling's firmware line** (round 2, F8) when another
    function on the same unrouted link has one that the bitmap and decision 10 allow. In Linux the
    first driver to enable its device chooses for the link and a sibling with another line is left
    in "IRQ routing conflict".
    **Round 3 (N2): only when that line is 9, 10 or 11.** The rule goes around the penalties, and
    the sibling may be a display function, whose line Linux never lets program a link and which
    may be stale: an AGP card on a stale line 5 made a slot card on the same link take IRQ 5 from
    an ISA sound card. Among 9, 10 and 11 the bitmap choice could have given the same IRQ. Round
    2's sentence "this is Linux's outcome when the sibling's driver loads first" does not hold for
    a display sibling and is withdrawn. A display sibling's line 9, 10 or 11 is still taken: the
    E500 model (socket 0 and the display on PIRQA, the display on 11) depends on it. Consequence:
    a sibling on 3-7 that comes later in the inventory is left in `route=conflict`, where round 2
    gave the link its line; when it comes first, its own line programs the link as in Linux.
15. **A firmware resume re-applies the links** (round 2, F5). `arch/sleep.c` restores the ELCR and
    configuration bytes 00h-3Fh; the router's link registers are above that, and the firmware's
    resume code writes its own values there. `pci_irq_resume` (called after `pic_pit_resume` on the
    ACPI path, `acpi/platform.c`, and on an APM resume, `core/power_platform.c`, before any device
    resumes) gives every link found routed or programmed at boot that now reads "not routed" its
    IRQ back, sets the ELCR bit if the firmware cleared it (the APM path does not save the ELCR)
    and re-applies a router's own sensitivity register. A link the firmware routed to another IRQ
    is left and counted. Linux does the same in two places: `i8259A_resume` restores the ELCR, and
    a driver's `pci_enable_device` on resume reaches `pcibios_lookup_irq(dev, 1)`, which finds the
    link unrouted and programs `dev->irq` ("assigned").
    **Round 3 (N5): the Interrupt Line register is written back too.** For every function of the
    inventory that is present (its vendor ID reads back), has a pin and a valid line and is not a
    compatibility-mode IDE function, 3Ch is written where it differs from the inventory's line.
    A VIA south bridge routes its internal devices by that register, and the APM path restores no
    header (after ACPI S3 `arch/sleep.c` does, so nothing is written there). Linux:
    `pci_restore_state` and `quirk_via_vlink`. The record counts them (`lines=`). This also runs
    on a machine whose table names no known router (a guessed or hardcoded line).
    **Round 3 (N6):** FinALi's sensitivity register 44h is written only when a bit changes, so a
    resume that finds the router as it was reports `writes=0`.
    **Round 3 (N4):** `tests/host/pci_irq_sources_test.py` fixes both call sites in source order.
16. **A function takes its link's IRQ whichever function routed the link** (round 3, found by the
    dry-run comparison). Rounds 1 and 2 wrote each function's line in its own turn of one loop. A
    function that cannot program its link (a display function, Linux's VGA rule) and comes before
    the function that does was left without a line although its link was now routed; a function
    given an IRQ by another function's guess was recorded as `route=firmware`. Now every lookup
    runs before any line is written, and the function that routes a link records the route for
    every function without a line on it, as Linux sets `dev2->irq` for all of them.
    **Round 4 (R4), the rule is general:** it is not limited to display functions. Any function
    without a line that could not route its link itself takes the IRQ a later function on the
    link programmed, for example one whose bitmap holds only IRQs of legacy owners (bitmap C000h:
    14 and 15) and that gets line 9 from a slot card on the same link. Such a line can be outside
    the function's own bitmap; the record's `mask_mismatch` stays 0 for it, because the field
    compares only the firmware's line with the bitmap.
17. **No guessed line for a display function on a link a router can program** (round 4, R1).
    Linux's "guessed" branch (`irq.c:1502-1504`) gives a function without a route the single IRQ
    of a one-bit bitmap. In this implementation the branch runs whenever the link stays
    unrouted: no router, a router without a write method, a router that refused the value, or a
    display function the VGA rule kept from programming the link. The last case is now excluded
    when the router can program links (`!(vga && pirq_router.set)` at the guess). The router has
    just read the link as unrouted, so a guess would hold an IRQ nothing is routed to (bitmap
    0020h: IRQ 5, refusing an ISA sound card's exclusive claim) and hand it, as the link's IRQ, to
    a later function on the link, which would program the link to it around the penalties: the
    class N2 closed for the sibling line. The display function's record says
    `route=none reason=vga_not_assigned`; it takes the link's IRQ if another function routes the
    link (decision 16). Without a router the guess stays, display functions included.

Not ported from Linux (round 2, F9), and why it is acceptable:

- the DMI quirks `broken_hp_bios_irq9` (HP Pavilion N5400 series: USB on link 59h reported on IRQ
  9, wired to 11) and `acer_tm360_irqrouting` (Acer TravelMate 360: the O2 CardBus bridge's line
  11 is link 68h, IRQ 10). CiukiOS has no DMI quirk table for steering; neither machine is a
  target. On them the `fn=` record shows `route=conflict`;
- `pci=usepirqmask` (`PCI_USE_PIRQ_MASK`): Linux's default is off, and so is this implementation's
  behaviour (a line outside the bitmap is kept and flagged `mask_mismatch=1`);
- `pirq_peer_trick` (peer root buses that only the table names): the registry enumerates buses by
  its own scan;
- the PCI BIOS call for the table (`PCI_BIOS_IRQ_SCAN`, `pcibios_get_irq_routing_table`): KB 182628
  lists it as Windows 98's third and fourth source; a machine without `$PIR` gets `table=none`;
- the I/O APIC paths.

Not steered: functions that appear after boot (a CardBus card takes its bridge's line, which is
right; a hot-docked bridge's devices keep the firmware's lines).

`drivers/audio_pci.c` and `drivers/ac97.c` kept their own read-only route proofs (fx-audioroute).
Since fx-vmpolish (2026-12-17) `audio_pci_routed` first asks this layer, through
`pci_irq_confirmed()`: true only when the function is routed, the table has an entry for it (after
the bridge swizzle) and the router in use, read live, gives the function's own line for that link
(or the link is hard-wired, F0h-FFh, to that line). A guess, a line only the firmware names and a
conflict are never confirmed. The older identity proofs remain for what this layer does not know;
see `docs/design/fx-audioroute.md`, "Shared rule".

## Records

All at boot, in this order, bounded by the table and the inventory (at most 3 + 33 + 32 lines):

```
[pirq] table=$PIR addr=fdf80 version=0100 bytes=96 entries=4 exclusive=0000 compatible=8086:7110 router_at=00:07.0 miniport=00000000
[pirq] router=PIIX/ICH at=00:07.0 id=8086:7110 steering=on elcr=0800 legacy_isa=0000
[pirq] entry=0 dev=00:04.0 slot=0 a=60/0e20 b=61/0e20 c=00/0e20 d=00/0e20
[pirq] fn=00:04.0 id=104c:ac1b class=0607 pin=A entry=00:04/A link=60 mask=0e20 firmware_line=255 readback=0 route=programmed irq=11 wanted=0 reason=ok mask_mismatch=0 claim=held
[pirq] done kept=1 programmed=4 other=0 unrouted=0 writes=6 held=0a00 elcr=0800->0a00
[pirq] resume links=4 reapplied=3 mismatch=0 refused=0 lines=0 writes=4 elcr=0800->0a00
```

(The values are those of the host test's E500 model, not of the machine.)

- `table=none` when there is no valid table; `table=$IRT` for a converted AMI table.
- `legacy_isa=` (on the `router=` line, or on the `table=none` line): the IRQs of the BDA's COM
  ports, which no link takes (decision 10).
- `router=none` with the address the table names when no handler accepts the device.
- `entry=`: one line per table entry, the first 32; `entries_omitted=N` after them.
- `fn=`: one line per function with a pin. `pin` is the function's, `entry=bus:dev/pin` the table
  entry and pin after swizzling, `firmware_line` the 3Ch value at enumeration, `readback` the
  router's answer for the link before any write, `route` one of `kept`, `programmed`, `hardcoded`,
  `guessed`, `firmware` (the firmware's line, no table route), `conflict` (`irq` is the line kept,
  `wanted` the link's IRQ), `none`; `reason` one of `ok`, `no_pin`, `no_table`, `no_entry`,
  `not_connected`, `no_router`, `no_irq`, `vga_not_assigned`, `safe_mode`, `reserved_irq`,
  `legacy_owner` (decision 10), `compat_ide` (decision 13); `wanted` is the IRQ the function did
  not take: the link's on a conflict, the link's or the one steering would have programmed for
  `safe_mode` (the IRQ a boot with steering gives the link, decision 7), `legacy_owner` and
  `compat_ide`, the readback for `reserved_irq`;
  `mask_mismatch=1` when the firmware's line is not in the link's bitmap (0 for a line the
  function gained from its link outside its own bitmap, decision 16); `claim` one of `held`,
  `none`, `exclusive_owner`, `refused`.
- `done`: the counts, the number of hardware writes, the held lines and the ELCR before and after.
  `unrouted` counts the functions with a pin left without a line, a compatibility-mode IDE
  function included.
- `resume`: one line per firmware resume when steering is on and a table was found. `links` is the
  number of links found routed or programmed at boot, `reapplied` those written back, `mismatch`
  those the firmware routed to another IRQ (left), `refused` those whose IRQ an exclusive owner
  has by now or the router would not take, `lines` the Interrupt Line registers written back
  (round 3), `writes` every hardware write of the resume.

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

Round 2 changed three expectations above: on the E500 model CardBus socket 0 takes the display's
line 11 (decision 14) and socket 1 takes 9, so IRQ 5 is not used and there is no conflict; the
T23 model has no write at all (decision 13); a kept route on an exclusively owned line is not
adopted (decision 10). Round 2 tests, each failing on commit 2cf530caf:

- F1: a link the firmware routed to 12 with the ELCR level or edge, a bitmap of 12 only, a
  function's own line 12, a hardcoded link to 12, a one-IRQ bitmap without a router: no holder, no
  ELCR write, no line written; the claims `i8042.c` makes still succeed in the model's registry.
- F2: the review's probes A (VIA 686, compatibility-mode IDE with pin A and line 14 on an unrouted
  link shared with a slot card) and E (a link that reads back 14, ELCR edge); a readback of 15 with
  no IDE function; a function's own line 14 or 15; a bitmap of 14 and 15 only; one native and one
  compatibility-mode controller; both native (14 is then used).
- F3: the review's probe D (every link unrouted, full bitmaps): 9, 10, 11 are programmed, 5 stays
  edge and unheld and an ISA card's exclusive claim of 5 succeeds; a bitmap of 3-7 only; a PCI
  function on 5 clears the penalty; the BDA's COM1, COM2 and COM3 move the choice between 3, 4, 5.
- F4: the review's probe B, and bridges that name a bus at or below their own.
- F5: the E500 model after a firmware resume (links unrouted, ELCR as at POST): three links and
  one ELCR bit written back, the 0CF8h selector preserved, no Interrupt Line written; a second
  resume writes nothing; a link the firmware moved is left; a kept link is re-applied; an
  exclusive owner refuses; Safe mode and no table do nothing; FinALi's sensitivity register.
  `tests/host/power_platform_test.c`: the APM resume events that restore the PIC also call
  `pci_irq_resume`, the time-update event does not.
- F6: Safe mode with a kept link and a function without a line, a one-IRQ bitmap, a hardcoded
  link: inventory, 3Ch and registry unchanged.
- F7: a compatibility-mode IDE function on a routed and on an unrouted link, with and without a
  line of its own; native-mode functions (81h, 8Fh) are steered.
- F8: two cards on one unrouted link; a sibling's line outside the bitmap or on 12 is not taken.

A bounded mutation run (28 single-line mutants of the round-2 code, each compiled and run once
under a time limit, only the exit codes kept) left four survivors, all redundant guards: the
holder's own legacy check (the lookup refuses first), the bus-0 stop (the bus-order rule covers
it), the bitmap choice for a compatibility-mode IDE function (the programming step refuses it), the
Safe mode gate on the 3Ch write (no IRQ is assigned in Safe mode).

Round 3 changed these expectations: the `resume` record has `lines=`; `pci_irq_routed` is false
for a line of a legacy owner. The E500, T23 and QEMU models give the same routes and writes as in
round 2. Round 3 tests, each failing on commit 0a3dd194a (every function was run alone against
that commit's `pci_irq.c`):

- N1 (`test_com_owner`): the review's probes Q1 (a link that reads back 4, ELCR edge or level),
  Q2 (a function's stale line 4 on an unrouted link) and Q3 (a bitmap of 3 and 4 only), a
  hardcoded link to 4, a one-IRQ bitmap without a router: nothing adopted, programmed, made level
  or held, and the `com-isa` claims of 3 and 4 succeed in the model's registry. Without the port
  in the BDA the firmware's route on 4 is kept as before.
- N2 (`test_sibling_limit`): the review's probe P4 (an AGP card on a stale line 5): the slot card
  takes 9 and an ISA sound card's claim of 5 succeeds; the same for sibling lines 3, 4, 6, 7 of a
  display or a slot card, and for 14 with native IDE channels; 9, 10 and 11 are taken.
- N3 (`test_exclusive_list`): the review's probe P1 (`exclusive=0020h`: both links take 5;
  `0c20h`: 5 then 10), lists without 5 and no list (9 and 10), a list that names 3 and 7, a
  listed 5 an exclusive owner holds.
- N4 (`tests/host/pci_irq_sources_test.py`): `acpi_sleep` calls `pci_irq_resume()` once, as its
  own statement at the function's brace depth, after the sleep call and `pic_pit_resume()` and
  before `power_devices_resume()`; `platform_resume` calls it after `pic_pit_resume()` inside
  `if(timers)` and before the worker is woken. Ten mutated copies of the two files (call removed,
  moved, made conditional, commented out) all fail it.
- N5 (`test_resume_lines`): the review's probe P7 (VIA 686, the internal USB function): link, ELCR
  bit and 3Ch come back; the E500 model with three registers reset; an absent function, a
  compatibility-mode IDE function and a function without a pin are not written; a guessed line on
  a machine without a known router; Safe mode and no table do nothing.
- N6: FinALi on a resume that changed nothing (`writes=0`) and one that reset 44h alone
  (`test_resume`); `test_dry_run`: the review's probe P9 (two unrouted links: 9 and 10), and for
  the E500, T23, QEMU and five other models and 3000 generated PIIX4 machines (routed and
  unrouted links, lines 0-14, display and IDE functions, exclusive lists, BDA COM ports) the IRQ
  the Safe mode records name for each function equals the one a boot with steering gives it,
  while Safe mode writes nothing; `test_routed_legacy`: `pci_irq_routed` on 12, 14, 15, 4 with
  and without their owners.
- Decision 16 (`test_link_order`): a display function without a line before the slot card that
  programs their link gets the line, the 3Ch write, the record and the holder.
- Round 4, R1 (`test_vga_guess_alone`, `test_vga_guess_before_card`: the round 3 review's probes
  G1 and G2): a display function without a line, bitmap 0020h, on an unrouted PIIX4 link. Alone
  on the link: no line, no holder, ELCR bit 5 edge, `pci_irq_routed` false, `reason=vga_not_assigned`,
  the ISA sound card's exclusive claim of 5 granted. Before a slot card with a full bitmap on the
  same link: the card programs 9 and the display takes 9. With no known router the display's
  line is still guessed (5). Both functions fail (exit 134) on the round 3 source.

A bounded mutation run of the round 3 code (31 single-change mutants, one at a time, each compiled
and run once under a time limit, only the exit code and the last 4 KiB of output kept): 29 failed
the suite at once; tests were added for the other two (a sibling's line above 11; the Safe mode
pre-pass counting a kept link's functions once) and all 31 fail it now.

These machine models are built from public register layouts; the real tables of the T23 and the
E500 are not in the tree. The first boot of each gives them (`[pirq] entry=` records).

## What the hardware boot must show

- E500: `[pirq] table=` and every `entry=` (the table has never been seen); for `00:04.0` and
  `00:04.1` a `route=programmed` or `route=kept` with an IRQ, then yenta's own result
  (`PCI irq N` instead of `PCI irq 0`); for the e100 its `route=` and `[net] ... mode=irq`.
- T23: `programmed=0` and `writes=0` in `[pirq] done`, the ELCR unchanged (`elcr=X->X`), every
  `fn=` line `route=kept` (or `firmware`) with `irq` equal to `firmware_line`, except the IDE
  function: `route=none irq=0 wanted=11 reason=compat_ide`, counted as the one `unrouted`. A
  function with a pin and `firmware_line=255` (or 0) other than the IDE one would take its link's
  IRQ and add one write; the host model has none. The CardBus bridges now have a line, so the PC
  Card port uses the PCI interrupt where it polled. After a standby: `[pirq] resume ...
  reapplied=0 mismatch=0 refused=0 lines=0 writes=0`. A non-zero `lines` would mean the firmware
  changed an Interrupt Line register over the suspend and CiukiOS put the boot value back.
- E500, after a standby: `[pirq] resume` with `reapplied=` equal to the links programmed at boot
  (or 0 if its firmware restores them), then the CardBus sockets and the e100 still in IRQ mode.
- Any machine: no `fn=` line with `irq=12`, `irq=14` or `irq=15` and `route=kept`/`programmed`;
  `held=` without bits 12, 14, 15; keyboard, PS/2 mouse and the boot disk as before. Round 3: the
  same for the bits of `legacy_isa=` (IRQ 3 and 4 with COM1 and COM2 enabled), and the COM ports
  as before.
- A Safe mode boot (round 3): the same records with `steering=safe_mode`, `writes=0`,
  `held=0000`; each `wanted=` is the IRQ the next boot with steering gives that function's link.

## Statements this record supersedes

`pci_irq_routed` is described as a "firmware-proven level route" (PIRQ plus ELCR) in
`docs/design/mesa-drm-port.md`, `docs/design/gpu-platform-complete.md`,
`docs/design/pccard-cardbus.md` and in comments of the DRM, DRI1 and PC Card callers. Since this
change it means "the function has a usable line" (decision 8); those callers' fallbacks are
unchanged.
