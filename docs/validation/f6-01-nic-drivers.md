# F6-01 NIC implementation and qualification boundary

Research before implementation, 2026-10-12. The existing registry provides
generation-bound claims, permanent quarantine and a shared INTx chain with a
250 us aggregate budget. AC97 already uses word-sized PCI Command writes and
pinned, registry-owned physical buffers. NICs use those same services.

Sources checked:

- [Intel 8255x developer manual, January 2003](https://media.digikey.com/pdf/Data%20Sheets/Intel%20PDFs/8255x%2C82562%20Ethernet%20Controller%20Developer%20Manual.pdf),
  sections 5, 6.3–6.5 and 7: EEPROM dummy-zero address width, SCB commands,
  simplified transmit/RFD layouts, configuration and MDI status.
  Table 3 specifies a 32-byte I/O aperture; QEMU's
  [eepro100 model](https://github.com/qemu/qemu/blob/v9.2.0/hw/net/eepro100.c)
  advertises 64 bytes. The validated QEMU flag selects that aperture;
  physical devices retain the documented 32-byte aperture.
- [Realtek RTL8139C(L) datasheet, revision 1.4](https://www.alphacron.de/download/hardware/RTL8139_14.pdf),
  sections 6.1–6.8 and 6.12: RX status/FCS, CAPR bias, wrap mode,
  four TX slots, W1C interrupt causes and inverse link status.
- [National Semiconductor DP8390D, July 1995](https://www.ardent-tool.com/datasheets/NS_DP8390D_NS32490D.pdf),
  sections 7–11: page ring, boundary/current separation, remote DMA,
  rounded word transfers and stop/reset state.
- [Realtek RTL8029AS datasheet](https://people.eecs.berkeley.edu/~kubitron/courses/cs194-24-S13/hand-outs/rtl8029as.pdf):
  PCI aperture, station-address PROM and DP8390-compatible registers.
- [RFC 826](https://www.rfc-editor.org/rfc/rfc826): Ethernet/IPv4 ARP
  fields and byte order.
- [QEMU network invocation](https://www.qemu.org/docs/master/system/invocation.html#network-options):
  explicit NIC plus user backend; gateway 10.0.2.2. This ARP test is IPv4
  user-network evidence only, not IPX/LAN qualification.

Implementation decisions within the directive:

- Kernel-owned Ethernet frames, 1514 bytes maximum without FCS, padded to
  60 bytes for transmission. No user or DOS guest buffer is DMA-addressable.
- Bounded interfaces and queues; one kernel thread copies received frames
  and calls the later stack input hook. IRQ callbacks mask/ack their source
  and schedule thread service; they never copy frames, wait or issue DMA.
- PCI root-bus PIIX routing is qualified on the QEMU twins by PIRQ and ELCR.
  Other routing uses documented polling with device interrupts masked.
  Safe mode skips discovery/activation. Firmware-running engines, power
  states other than D0 and conflicting registry claims refuse takeover.
- DMA uses contiguous kernel pages within the direct map (well below the
  devices' 32-bit address mask), with ordering barriers at ownership changes.
  Proven stop detaches callbacks before release; a fault or failed idle
  proof retains all resources and pages until reboot, without retry/reset.
- e100 uses simplified CU blocks and eight RFDs with a moving end marker;
  RTL8139 uses an 8 KiB ring with explicit wrap copying and four TX slots;
  NE2000 uses word-wide PIO remote DMA and a page ring in on-card RAM.
  Its station PROM distinguishes the RTL8029AS packed layout (section 6.2.2)
  from the duplicated word layout in the
  [QEMU NE2000 model](https://github.com/qemu/qemu/blob/v9.2.0/hw/net/ne2000.c)
  using the PROM signature, with host fixtures for both.
- e100 reads MII status twice for latch-low link state. RTL8139 reads MSR.
  DP8390 has no PHY link-status register: NE2000 reports `unknown` while
  running, rather than inventing cable-status evidence.
- The new `f6:net-arp` selector is explicit, outside the existing hardware
  sweep. The probe verifies an addressed ARP reply and TX completion.
  The interface is provisional pending the lead's F6-00 network contract;
  this directive does not introduce sockets or a BSD compatibility layer.

Host and target compilation results are recorded in
`build/codex/f6-01-report.md`. QEMU and physical qualification belong to the
lead and have not been performed by the implementer.

## F6-09: e100 receive completion in interrupt mode

Research before implementation, 2026-10-16:

- The [Intel manual](https://media.digikey.com/pdf/Data%20Sheets/Intel%20PDFs/8255x%2C82562%20Ethernet%20Controller%20Developer%20Manual.pdf),
  sections 6.3.2, 6.4.2.5, 6.4.3.1.2 and 6.5.1–6.5.2, separates
  byte 1 (W1C causes), byte 2 (CU/RU command) and byte 3 (interrupt
  control). CUS is bits 7:6; RUS is bits 5:2. TCB C reports DMA completion;
  reuse also waits for CU idle. An RFD uses C/OK in status and F/EOF in
  count. Masking byte 3 cannot overwrite a pending byte-2 command.
- [QEMU v10.0.0 eepro100.c](https://raw.githubusercontent.com/qemu/qemu/v10.0.0/hw/net/eepro100.c),
  `nic_receive`, writes the count as `size`, without F/EOF. This differs
  from the directive's `0xc000 | size` assertion and the old host fixture.
  The v9.2.0 URL above was unavailable during this research; v10.0.0 and
  [upstream master](https://raw.githubusercontent.com/qemu/qemu/master/hw/net/eepro100.c)
  were checked. The run's exact QEMU binary remains the lead's validation
  boundary. `eepro100_write1` handles the three SCB bytes independently;
  `eepro100_acknowledge` clears only written causes. Repeating an ack,
  including zero after the ISR, does not alter descriptors or unit states.

Decision: accept a completed, bounded RFD with both count flags absent only
on the existing `CBI_F_SMBIOS_QEMU` profile. Physical controllers still require
both flags; partial flags and oversized counts remain faults everywhere.
Keep descriptor polling independent of interrupt delivery, retain the TX
deadline and CU-idle proof, and preserve the mask/W1C order. No netif or
admission-policy change is needed. In particular, the separately reported
`rtl8139-qemu-t23` refusal with `reason=firmware_active` is unchanged.

The host regression covers the ARP request, mask/W1C ISR and worker receipt,
both count formats, early/late/lost/shared interrupts, CU completion timing,
busy SCB commands, and real DMA/register faults. Host results and the exact
reproduction values are recorded in `build/codex/f6-09-report.md`; integrated
`i82559er-qemu-t23` and `f4-audio` evidence remains with the lead.

## F6-22: e100 RFD status information bits

Research 2026-10-22 (record: `2026-10-22-f6-22-network-state.md`). The
manual's table 49 sets status bit 5 for every Ethernet II (type) frame and
bit 1 for every frame not addressed to the individual address; Linux e100
tests only C and OK; QEMU's `nic_receive` sets bit 1 for broadcast and
multicast. The receive check above rejected any of bits 12:0, so physical
controllers counted every frame as an error and QEMU dropped broadcasts.
Decision: only bits 11, 10, 9, 8, 7 and 4 (mask `0x0f90`) mark a damaged
frame; the host model now writes the device-specific status bits.

## Admission of QEMU's RTL8139 and NE2000 power-on states (2026-12-25)

The f6-net run on the 1.0.0-beta.1 candidate (abd665a65, image `c049471d…`)
stopped at its first case: `rtl8139-qemu-t23` refused the card with
`reason=firmware_active` (the refusal recorded as pre-existing in the F6-09
section above); the runner then marked the other 23 cases `not_run`.

Sources, QEMU v11.1.4 (the workstation's QEMU):

- [hw/net/rtl8139.c](https://gitlab.com/qemu-project/qemu/-/raw/v11.1.4/hw/net/rtl8139.c):
  `rtl8139_reset` sets `bChipCmdState = CmdReset`, and only
  `rtl8139_ChipCmd_write` clears it ("Deassert reset pin before next read").
  `ChipCmd` therefore reads `0x11` (reset, RX buffer empty) from power-on to
  the first driver write, with both engines off. The model's revision is
  `0x20` (RTL8139C+), so the card binds to `8139cp`, as Linux 6.12 decides
  (`8139too` refuses revisions from `0x20`, `8139cp` refuses older ones).
- [hw/net/ne2000.c](https://gitlab.com/qemu-project/qemu/-/raw/v11.1.4/hw/net/ne2000.c):
  `ne2000_reset` sets only ISR and the PROM; `s->cmd` keeps its zeroed value,
  so CR reads `0x00` (neither STA nor STP). A DP8390 resets to STP.
- [e1000.c](https://gitlab.com/qemu-project/qemu/-/raw/v11.1.4/hw/net/e1000.c),
  [pcnet.c](https://gitlab.com/qemu-project/qemu/-/raw/v11.1.4/hw/net/pcnet.c),
  [tulip.c](https://gitlab.com/qemu-project/qemu/-/raw/v11.1.4/hw/net/tulip.c),
  [eepro100.c](https://gitlab.com/qemu-project/qemu/-/raw/v11.1.4/hw/net/eepro100.c):
  CTRL without RST and RCTL/TCTL clear; CSR0 `0x0004` (STOP); CSR5 `0xf0000000`
  and CSR6 `0x32000040` (no SR/ST); SCB memory cleared. These states already
  pass their drivers' idle checks.

The idle checks are CiukiOS admission glue (Linux has none: it resets the
chip), meant to leave a controller alone while firmware has an engine
running. Decision: activity is an enabled engine only.

- RTL8139 (`net_rtl8139.c`) and 8139cp (`netlinux/8139cp.c`): RxEnb/TxEnb in
  ChipCmd, or CpRxOn/CpTxOn in CpCmd. The reset bit alone is not activity;
  a chip stuck in reset still fails the bounded reset (`rtl_reset`,
  `cp_reset_hw`).
- NE2000 (`net_ne2000.c`, `netlinux/ne_isa.c`): STP is idle; STA without STP
  or TXP is activity (the PCI driver also refuses a page other than 0; the ISA
  driver checks the page only before it reads register 7, CURR in page 1). CR
  with neither STA nor STP is idle only when ISR.RST (`0x80`) is set without
  OVW (`0x10`, RST with OVW is an overflowed running chip): a DP8390 stops only on STP, and Linux
  `lib8390` leaves a running chip at CR `0x20` (`do_set_multicast_list`,
  `__ei_interrupt`, third_party/linux-netport2-6.12/8390/lib8390.c), while RST
  is "set when NIC enters reset state, cleared when a Start Command is issued"
  (DP8390D). QEMU's power-on state (CR `0x00`, ISR `0x80`; any CR write without
  STP clears RST, ne2000.c) is admitted and the driver's own reset completes
  from it; CR `0x20` with RST clear is refused. `netlinux/pcnet_cs.c` keeps
  its STP check (PC Card admission runs no idle check; it is only the quiesce
  proof).
- The four `rtl8139-*` f6-net cases expect `driver=8139cp`. The native
  `net_rtl8139.c` (revisions below `0x20`) now has host-model evidence only:
  QEMU has no pre-C+ RTL8139 model (network-contract.md, RTL8139 row).

Host evidence: `tests/host/net/run.sh` (the RTL8139 model admitted from
`0x11`; the NE2000 model, with a QEMU-like reset port that sets RST and leaves
CR, admitted from CR `0x00`/ISR `0x80` and its reset completing; refused for
CR `0x02`, `0x25`, `0x20` and `0x00` without RST, `0x20` with RST+OVW, and page 1) and
`tests/host/net/netlinux_run.py` (8139cp idle from `0x11` with CpCmd clear,
not idle with RxOn, TxOn, CpRxOn or CpTxOn; the ISA NE2000 rows as the PCI
ones). The new checks fail on the code before this change, and the refusal
rows fail on a first draft that admitted any CR without STA (review
rv-nicadm).
