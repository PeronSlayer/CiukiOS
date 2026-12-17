# PIIX4 boot DMA refusal and usable PIO

fx-vmata, 2026-12-17. Research and implementation boundary.

The donor is [Linux v6.12 ata_piix.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/ata_piix.c),
driver version 2.13. Its PCI table selects PIIX4 for 8086:7111, including
subsystem 15ad:1976. Both entries allow UDMA0–2 and use 40-wire cable policy.
`piix_set_piomode` programs IDETIM/SIDETIM and disables the unit's UDMA bit;
`piix_set_dmamode` writes UDMATIM before enabling UDMACTL. ICH alone uses
the additional clock fields. The VMware operation masks spurious bus-master
DMA_ERR; it does not change timing programming. These callbacks do not
verify PCI write echoes. Linux accesses IDETIM and UDMATIM as words;
CiukiOS's bounded plans use byte accesses. The logs do not establish an
access-width emulation defect, so this fix does not guess one.

The [Intel 82371AB datasheet, April 1997, 290562-001](https://0x04.net/~mwk/doc/intel/82371ab.pdf)
sections 5.1.10–5.1.13 separate IDETIM (40h/42h), SIDETIM (44h), UDMACTL
(48h) and UDMATIM (4Ah). UDMA0/1/2 use encodings 0/1/2; PIO timing is
independent of these UDMA fields. PIIX4 has no ICH clock/cable register at 54h.

CiukiOS already has those UDMA limits, masks, encodings and ordering. Its
boot path preserves firmware PIO timing instead of selecting faster PIO or
MWDMA. Its additional byte write/read-back check can refuse a DMA plan;
previously that refusal called the ATA command-failure path and quarantined
both devices. C6h and A1h in that diagnostic name the last completed commands,
not evidence that SET MULTIPLE or IDENTIFY PACKET failed. Error=01 with
status=50 has ERR clear and is not an ATA command error
([ATA/ATAPI-6, T13/1410D revision 3a](https://www.read.seas.harvard.edu/~kohler/class/04f-aos/ref/hardware/ATA-d1410r3a.pdf),
sections 7.15.6.7, 8.16 and 8.49).

The supplied VMware logs contain no timing-register values or return code.
They establish that a plan was selected and programming refused, but cannot
distinguish an idle-fence refusal from a particular rejected config write.
Do not invent observed PCI values or relax selected-bit verification for all
8086:7111 devices. Add stage-specific diagnostics with expected and observed
values. Host models cover both ignored UDMA writes and an active peer master;
those are hypotheses compatible with the logs, not measured VMware registers.

Before SET FEATURES is issued, roll back partial config plans in reverse
order, verifying each owned mask. If the previous configuration is restored
and the local device and bus master are idle, keep the already identified
device in PIO and log the refusal reason. Retain containment if rollback or
local idle proof fails. Apply this to disk and packet discovery. Published
EH and power-restore callers continue to receive programming errors.

This is the existing CiukiOS firmware-PIO policy, with safe recovery of the
pre-command state; it is not a claim that Linux's unchecked timing callbacks
return this error. The lead must capture the new diagnostics on VMware to
identify the exact emulated register behaviour and qualify boot and Setup.
