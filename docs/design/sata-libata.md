# SATA libata port (fx-sata)

## Sources and implementation boundary

The donor is Linux **v6.12**, consistently for all controllers. Exact source
files and their SHA-256 digests are retained in
`third_party/linux-sata/UPSTREAM.json`; the upstream files keep their notices.

Primary sources:

- [sata_sil.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_sil.c):
  per-port MMIO layout, large-block PRDs, BMDMA2 start/stop, interrupt source
  filtering, Seagate mod15write and R_ERR-on-DMA-activate errata.
- [sata_via.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_via.c):
  VT6420 boot-only SCR access, VT6421 BAR layout and WD FIFO workaround.
- [sata_promise.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_promise.c)
  and [packet definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_promise.h):
  packet submission, PRD tail workaround, HDMA reset, sequence acknowledgement.
- [sata_nv.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_nv.c):
  nForce2/3/CK804 SFF transport, separate hotplug status and occupied-port
  hardreset restriction. ADMA is disabled by default upstream.
- [sata_sis.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_sis.c),
  [sata_uli.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_uli.c),
  [sata_svw.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/sata_svw.c):
  SCR selection, combined topology, four-port ULi offsets and K2's 16-bit
  taskfile / start-before-command ordering.
- [ata_piix.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/ata_piix.c):
  ICH5/ICH6 port maps and PCS enable sequence. A SATA channel has no PATA
  cable restriction or host UDMA timing registers; a combined PATA channel
  uses the donor's PATA timing and cable handling.
- [ahci.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/ahci.c),
  [libahci.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libahci.c),
  [AHCI definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/ahci.h):
  controller reset, command/FIS DMA ownership, engine stop proof and IRQ W1C.
- [pata_hpt37x.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/pata_hpt37x.c)
  (`hpt372_filter`) and
  [pata_hpt3x2n.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/pata_hpt3x2n.c)
  (`hpt372n_filter`): Marvell SATA bridges mask UDMA1/2/3 and all MWDMA,
  rather than refusing every SATA disk.
- [libata documentation](https://github.com/torvalds/linux/blob/v6.12/Documentation/driver-api/libata.rst):
  freeze/abort/reset/revalidate, task-context error handling and device identity.
- [pata_sis.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/pata_sis.c):
  `sis_info133_for_sata`, FIFO/cable handling and 100/133 timing tables for
  the PATA half of the SiS combined mode.
- [ATA definitions](https://github.com/torvalds/linux/blob/v6.12/include/linux/ata.h)
  and [PCI identities](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h):
  the SATA IDENTIFY predicate and numeric NVIDIA PCI constants.

The existing CiukiOS adapter is SFF PATA, with eight channel inventory slots,
the shared request executor/cache/partition services, bounded DMA pins and
failures that quarantine an issued uncertain request. Controller discovery
alone must never be reported as working disk I/O. Native SATA adapters must
preserve those ownership and durability contracts; no alternate filesystem,
cache, or Setup-only raw write path is permitted.

The Windows 98 Resource Kit, chapter 10 (`wrkc10_1.htm`, locally supplied,
not redistributed), describes protected-mode file I/O. It informs the common
disk-service boundary, not the SATA register protocol (these controllers
postdate Windows 98).

## Adaptation decisions

1. Retain native/combined firmware mode and use the donor's port map.
   Do not convert AHCI/RAID personalities by guessing PCI IDs.
2. HighPoint SATA detection follows `ata_id_is_sata`: IDENTIFY word 93 is
   zero and word 80, cast to a signed 16-bit integer, is at least 0020h.
   Word 76 does not participate. The same predicate bypasses the PATA
   drive-cable report as `ata_drive_40wire` does, while retaining the host
   cable limit. Apply the mode filter only to the donor's bridge-capable
   operation families. Keep the existing timing and clock transactions.
3. An ICH SATA channel bypasses PATA timing/cable programming; combined PATA
   channels retain it. PCS writes are verified and followed by 150 ms only
   when an enable bit changed, before reset/discovery.
4. Host register models establish software behaviour only. Hardware and image
   acceptance, including supported boot firmware paths, remain lead gates.

## Runtime adaptation inventory

| Donor operations | CiukiOS adaptation |
| --- | --- |
| PCI ID tables and libata port information | The 1998-2004 list `sata_ids`, with distinct PCI class gates for Intel IDE and AHCI; 38 match rows / 36 distinct identities. Per fx-isosata, the generic `01:06:01` entry follows these rows, as in Linux v6.12 `ahci_pci_tbl`. AHCI register extent uses CAP.NP and the highest PI bit under resource ownership. Lead decision 3 maps present implemented ports first, then empty implemented ports in physical order, into the existing free channels; each unassigned implemented port is logged, without rejecting the controller for its port count. |
| `sil_port`, `sil_init_controller`, `sil_fill_sg`, `sil_bmdma_*`, `sil_host_intr`, `sil_freeze/thaw`, `sil_set_mode`, `sil_dev_config` | Exact register offsets, UDMA5 ceiling, large-block PRD length format, BMDMA2 engine control, FIFO/R_ERR/steering fixes, SError acknowledgement and mod15write model list. CiukiOS provides pinned contiguous bounce RAM. |
| VIA `svia_configure`, `vt6420_prereset`, `svia_tf_load`, `vt6421_*` | BAR layouts, control-before-Device loading, boot-only VT6420 SCR sequence, no-op freeze acknowledgement, VT6421 PATA timing/cable tables and WD FIFO fix on the donor's SError value. |
| NVIDIA `nv_nf2_*`, `nv_ck804_*`, `nv_host_intr`, `nv_hardreset` | SFF register transport, SATA-space enable, per-port interrupt nibbles and hotplug freeze. Occupied ports resume and use SRST; no COMRESET is issued to an occupied nForce port. The donor's default non-ADMA path is used. |
| SiS `get_scr_cfg_addr`, `sis_scr_*`, `sis_init_one`, `sis_133_*` | PCI-config/SCR BAR selection, combined channel/unit topology, FIFO/cable and PATA timings. The donor's byte write in `sis_133_set_piomode` is retained; it is not silently promoted to a dword. |
| ULi `uli_init_one`, `uli_scr_*` | Four-port M5287 taskfile/control/BMDMA offsets and PCI-config SCR addresses; M5289 two-port map. The donor disables hardreset, so recovery uses PHY resume and SRST. |
| K2 `k2_sata_setup_port`, `k2_sata_tf_load`, `k2_stat_check_status`, `k2_bmdma_*` | Four-byte taskfile stride, 16-bit high/low loading, 32-bit Status reads, and bus-master start before issuing an ATA DMA command. |
| Promise `pdc_host_init`, packet header/footer, `pdc_fill_sg`, `pdc_packet_start`, `pdc_interrupt`, reset/freeze/thaw helpers | Exact ATA packet encoding, 164-byte final-PRD workaround, sequence IDs, sequence mask acknowledgement, SATA/PATA optional port, Gen-II PHY/debug/FPDMA reset widths, hotplug and per-port hardreset ordering. The host oracle compiles the original packet helpers. |
| Intel `ich5/6/6m_map_db`, `piix_init_pcs`, PATA timing helpers | Exact maps, reserved-map refusal, 150 ms PCS enable delay/readback, unit masks, combined PATA PIO0/UDMA timing fields and cable ceiling. Native/compatibility firmware mode is retained. |
| `ahci_reset_controller`, `ahci_intel_pcs_quirk`, command/FIS layout, start/stop engine, power-up, IRQ and hardreset operations | ICH6/6R/7 and generic class-gated AHCI, capability/PI preservation, one command slot, 32-bit pinned command/FIS/bounce addresses, AHCI's STATUS/ERROR/CONTROL offset order, FIS reception before COMRESET and command restart, bounded readiness before signature classification, CR/FR stop proof, original interrupt masks and W1C order. For the reviewed `8086:2922` and `8086:2829` IDs only, Linux v6.12's `board_ahci_pcs_quirk` assignment enables the PI bits in the PCS_6 PCI word (`0x92`) before presence sampling. No vendor-wide quirk or SFF fallback is added. |
| `hpt372_filter`, `hpt372n_filter` | Mask UDMA1/2/3 on bridge-capable HighPoint families. The pre-existing PATA transport selects no MWDMA. Older HPT366/370/370A keep their donor filters. |

The common transport is a CiukiOS adapter, not a compiled Linux libata/SCSI
subsystem. It keeps task-context command execution and the existing
`blk_queue` scheduler/cache/partition/mount services. Register I/O, registry
claims, pinned buffers, IRQ chaining and kernel waits replace the Linux
platform services. Commands on one PCI function are serialized by its mutex;
separate functions retain separate executors. Every issued request has one
absolute command deadline. Intel compatibility channels claim their fixed
taskfiles and exclusive IRQ14/15, using the normal PIC handlers; native
channels use a qualified shared PCI INTx route. IRQ owner names are compared
as strings because the registry copies them into its chain records.

Each implemented port owns one pinned 4 KiB descriptor/FIS page and a pinned
128 KiB bounce allocation. SATA requests use at most 64 KiB; the larger
platform allocation also satisfies the existing F1 SFF scratch contract when
a combined PATA optical channel is handed back to that transport. Resource
claims precede register programming and all engines are stopped before
enabling PCI bus mastering.

Error handling freezes the port, stops or contains DMA, resets/resumes the
link using the controller-specific rules, revalidates serial/model/capacity
and renegotiates transfer mode. A shared unit is also revalidated after
reset. The failed request is returned once; an uncertain write or flush is
quarantined and never replayed as successful durability. A failed DMA stop
retains all DMA pins/claims, verifies PCI bus-master/INTx revocation where
possible, and reports failure without a new panic path.

**Amendment fx-ataerr (2026-11-28).** The failed request is now handled per
request as Linux v6.12 libata does ([ata-error-handling.md](ata-error-handling.md)):
`execute()` records the donor interrupt handler's class, a device error
(media, IDNF, ABRT) is revalidated after the libahci engine restart without a
reset and fails that request only; a frozen port is reset with
`ATA_EH_DEV_TRIES`; READ/WRITE are retried with sd's budget (writes too, so
the sentence above about never replaying an uncertain write applies to a
FLUSH only, which follows `ata_eh_maybe_retry_flush`); speed-down lowers the
SATA link speed (SControl SPD), then the UDMA mode. A lost device and a
master that cannot be stopped keep the containment above.

**Correction fx-ahcieh (2026-12-16).** The
[completion and engine audit](../validation/fx-ahcieh.md) records the Linux
v6.12 sequences used for received taskfiles, ST-only recovery, reset readiness,
pending IRQ retirement and deferred AHCI speed programming. Caller budgets
end at command boundaries, as on PATA; issued native SATA I/O and EH keep
their device deadlines. Full CR/FR stop proof remains the teardown boundary.

The [fx-ahciqemu startup audit](../validation/fx-ahciqemu.md) adds the
QEMU 11.1.4 reset/IDENTIFY register model and records the Linux v6.12
completion rule: PxCI and error interrupts decide success; the saved PIO
E_Status is a result, including a possible DRQ bit. It also documents AE
verification, power/FIS sequencing, PCI mastering before receive DMA and
the bounded per-port startup failure record.

## Integration and qualification boundary

Discovery fills ordinary `ata_device`/`blkdev` records. Storage mounting,
partition views, ScanDisk and disk management use their existing interfaces.
Setup uses the same identity and checks plain-disk RAID metadata, durability
and quarantine before allowing installation. Discovery performs no disk
write or flush. Device Manager reports native ATA/SATA channels, PCI disks,
the donor driver name, transfer mode and quarantine state. Ledger families
come from the actual match table; host evidence is not a hardware works claim.

An ATAPI signature on an ICH/SiS combined PATA channel delegates the channel
to the existing F1 PIO/ATAPI discovery and request path. It keeps the normal
optical media lifecycle, shared disk/cache services, Setup checks and
`ata-pio` admission identity. Its IRQ/resource aliases and resident DMA
scratch remain owned by the native host. Optical DMA negotiation stays
disabled for this handoff. The existing power fence rule still accepts a
contained, stopped optical-only channel; a stopped fixed-disk channel blocks
the fence.

Base fixed disks have 512-byte logical sectors, with LBA28/LBA48 and PIO/DMA
commands. NCQ/ADMA, PMP/FBS, TRIM, SATA ATAPI and suspend/context replay are
not enabled. A controller with SATA disks makes the existing suspend-readiness
check refuse an unqualified sleep. Hot-unplug is contained and quarantined;
replacement-media remount is not automatic. Controller storage remains pinned
for its boot lifetime, including empty ports and faults.

`tests/host/sata_run.sh` exercises all match rows and implemented ports,
combined maps, PIO/DMA LBA28/LBA48 reads/writes, flush, device/bus errors,
timeouts, identity changes, hotplug sources, resource/descriptor refusals,
native resource/pin ownership and queue callbacks. It compares source tables
and Promise packets with the pinned Linux files, compiles every affected C
unit with the canonical target flags, and checks new external symbols with
`nm`. `tests/host/ata_chipset_run.sh` retains the SFF/ATAPI/cache/partition
regression suite, exercises the HighPoint bridge filter and runs the real F1
combined PATA optical handoff. AHCI models delay the signature FIS after PHY
readiness and refuse an indefinitely busy reset before issuing any command.
