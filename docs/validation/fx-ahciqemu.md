# AHCI startup and IDENTIFY audit

Research date: 2026-12-16. Directive: `docs/directives/fx-ahciqemu.md`.

## Sources and decision before implementation

The installed `qemu-system-i386 --version` and the supplied evidence both
report **11.1.4**; `pc-i440fx-9.2` is the machine compatibility profile.
Read upstream [QEMU v11.1.4 ahci.c](https://github.com/qemu/qemu/blob/v11.1.4/hw/ide/ahci.c)
and [ich.c](https://github.com/qemu/qemu/blob/v11.1.4/hw/ide/ich.c).
The latter exposes six ports and BAR5. In `ahci_reset`, GHC is AE and
PxCMD is SUD|POD. `ahci_reset_port` starts PxTFD at 7fh and PxSIG at
ffffffffh; the initial D2H updates them only when FIS reception is enabled.
`ahci_cond_start_engines` maps CLB for ST and FB for FRE, setting CR/FR;
`ahci_port_write` retires CI/SACT on ST falling and resets on DET 1 to 0.
`ahci_pio_transfer` saves the pre-transfer status in PIO Setup E_Status;
`ahci_cmd_done` retires CI and sends a D2H after IDENTIFY.

Use the existing pinned **Linux v6.12** donor:

- [libahci.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libahci.c):
  `ahci_enable_ahci`, `ahci_reset_controller`, `ahci_init_controller`,
  `ahci_stop_engine`, `ahci_stop_fis_rx`, `ahci_start_fis_rx`,
  `ahci_power_up`, `ahci_start_port`, `ahci_port_resume`,
  `ahci_do_hardreset`, `ahci_do_softreset`, `ahci_qc_complete`,
  `ahci_qc_fill_rtf`.
- [ahci.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/ahci.c):
  `ahci_init_one`, `ahci_pci_tbl`, `ahci_intel_pcs_quirk`.
- [libata-core.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-core.c):
  `ata_qc_complete`, `ata_exec_internal`.

Inspection finds an extra status rejection in CiukiOS `execute`: after
successful PxCI retirement it treats the saved PIO E_Status DRQ bit as an
I/O error. Linux completes from CI and error interrupts and fills this
taskfile as a result, without applying that extra rejection. Keep the
protocol-specific result FIS and the existing interrupt/error recovery;
remove the extra success rejection. This is a general libata completion
rule, without PCI ID or emulator detection.

Align the startup details with the same donor: verify AE before HR and
again after HR, separate power-up from enabling FRE, then start ST. Keep
the existing direct-link hardreset, shared EH deadline, readiness/signature
classification, stop proof, sparse PI extent, and exact PCS quirk IDs.
Direct ATA hardreset succeeds without the PMP-specific follow-up SRST.
Add one failure record per physical port, including step, wait and the
requested MMIO register snapshot. Guest confirmation belongs to the lead.

## Sequence comparison and implementation

All Linux references below are v6.12, under `drivers/ata/`.

| Step | Donor | CiukiOS result |
| --- | --- | --- |
| AE, HR | `libahci.c`: `ahci_enable_ahci`, `ahci_reset_controller` | Verify AE with up to five writes before CAP/PI and HR; verify again after the bounded host reset. |
| CAP/PI, PCI | `ahci.c`: `ahci_init_one`, `ahci_intel_pcs_quirk` | Preserve capability/map, sparse port extent and existing PCS IDs. Enable PCI mastering after pinning buffers, before receive DMA starts. |
| ST/CR, FRE/FR | `libahci.c`: `ahci_init_controller`, `ahci_stop_engine`, `ahci_stop_fis_rx` | Existing full stop before replacing addresses; preserve ST-only EH and retained pins on a failed stop. |
| Power, CLB/FB | `libahci.c`: `ahci_power_up`, `ahci_start_fis_rx`, `ahci_start_port`, `ahci_port_resume` | Separate power-up, S64A-gated high address words, low addresses, FRE, then ST. |
| SERR, DET, TFD | `libahci.c`: `ahci_do_hardreset`, `ahci_check_ready`; `libata-sata.c`: `sata_link_hardreset` | Existing SError/IS order, COMRESET, PHY debounce and BSY/DRQ readiness under the absolute deadline remain. |
| SIG, SRST | `libahci.c`: `ahci_dev_classify`, `ahci_do_softreset` | Keep mid/high signature classification and direct-link COMRESET; no PMP/SRST expansion. |
| IDENTIFY | `libahci.c`: `ahci_qc_complete`, `ahci_qc_fill_rtf`; `libata-core.c`: `ata_qc_complete`, `ata_exec_internal` | Use CI/error state for success. Save PIO E_Status as the result without reinterpreting DRQ as a failure. |

The host ich9 model now starts with the actual reset values, requires mapped
CLB/FB for CR/FR, sends the signature only after FRE, and retains the PIO
Setup `58h` alongside IDENTIFY's final D2H `50h`. On the original driver,
both physical ports 0 and 5 fail IDENTIFY with `-5`, CI=0 and TFD=50h.
The corrected driver completes IDENTIFY, a sector read, a sector write and
FLUSH. The evidence's original single error record cannot exclude an
additional guest-only failure; the lead must run the prescribed QEMU case.

The private I/O seam reports the first failure per physical port before
stop/containment changes its registers. The native owner emits the existing
`[ata%u]` family with `start_step`, error, milliseconds waited, GHC, CAP, PI,
PxCMD, PxTFD, PxSSTS, PxSERR, PxIS, PxSIG and PxCI. Before resource ownership,
unavailable MMIO is represented by `ffffffff` without accessing unclaimed
addresses. Controller initialization failures report the affected implemented
ports within the owned BAR extent. The longest record fits the ordinary
256-byte logger. No ABI/SDK change or new panic path is involved.

Host verification, the counterfactual and exact lead reruns are in
`build/codex/ahciqemu-report.md`.
