# AHCI completion and recovery audit (fx-ahcieh)

Research and implementation date: 2026-12-16. The directive supplied in this
worktree is `docs/directives/fx-ahcieh.md`, including the Round 2 amendments
and the lead's review. Guest acceptance remains the lead's responsibility.

## Sources and decisions

The donor remains Linux **v6.12**, already pinned with hashes under
`third_party/linux-sata/`. The emulation reference is **QEMU v9.2.0**.

- [libahci.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libahci.c):
  `ahci_stop_engine`, `ahci_start_engine`, `ahci_start_fis_rx`,
  `ahci_stop_fis_rx`, `ahci_port_resume` and `ahci_error_handler` distinguish
  stopping command execution from disabling FIS DMA. Preserve reception
  throughout error recovery; a full stop (CR then FR) remains necessary before
  replacing DMA addresses or releasing resources at shutdown.
- The same file's `ahci_do_hardreset`, `ahci_hardreset`, `ahci_check_ready`
  and `ahci_port_clear_pending_irq` stop ST, seed the receive area with BUSY,
  acknowledge SError, port IS and host IS, reset the link with reception
  enabled, wait for readiness, then restart ST. Share this sequence between
  probe and recovery. No PMP/NCQ/FBS is enabled; successful direct-link
  hardreset does not require the separate `ahci_do_softreset` SRST/CLO path.
  `ahci_kick_engine` was inspected: CLO belongs to that softreset/internal
  command path and is not a substitute for COMRESET or stop proof.
- [libata-sata.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-sata.c)
  (`sata_link_hardreset`, `sata_link_resume`, `sata_down_spd_limit`,
  `sata_set_spd`) requires a 1 ms DET assertion, 200 ms PHY settling before
  debounce and SError acknowledgement. Change an AHCI speed limit with the
  PHY disabled at the next hardreset, rather than editing SPD on a live link.
  [libata-core.c](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-core.c)
  (`ata_wait_ready`) waits for device readiness in addition to PHY presence.
- `ahci_handle_port_interrupt`, `ahci_error_intr`, `ahci_qc_complete`,
  `ahci_qc_fill_rtf` and `ahci_qc_prep` in libahci were compared with the
  adapter. For this single-slot non-NCQ transport PxCI determines completion;
  PxSACT is not the active-command register. Error IRQs retire SError.
  Successful PIO data-in uses PIO Setup E_Status; other completed commands
  and device errors use D2H Register FIS. FLUSH has PRDTL=0 and no data PRD;
  ordinary writes use DMA WRITE (EXT), followed by an explicit FLUSH, not FUA.
  `ahci_qc_issue` does not poll stale PxTFD between completed commands;
  the preceding PxCI completion proves that the slot can be reused.
- [QEMU ahci.c](https://github.com/qemu/qemu/blob/v9.2.0/hw/ide/ahci.c)
  (`ahci_port_write`, `ahci_reset_port`, `ahci_init_d2h`, `ahci_cmd_done`,
  `ahci_clear_cmd_issue`, `ahci_write_fis_d2h`) clears CI/SACT on ST falling,
  resets on DET 1 to 0, and emits the initial D2H only with receive DMA
  enabled. Model these rules instead of completing every command immediately.

## Failure mechanisms in this tree

1. `native_delay` treated `blk_request_interrupted()` as `-FS_EIO` even
   while a command was outstanding or EH was running. A caller deadline can
   therefore turn a successful command with status 50h into an HSM error;
   the expired caller also aborts every subsequent reset delay. If the delay
   precedes issue, `port.command` still names the previous command. This is
   consistent with the guest's clean status, stale-looking opcode and four
   immediate reset failures, but the original log lacks IRQ/issue snapshots
   to prove which branch produced that particular failure. Follow the
   existing PATA f1-92 rule: honour caller interruption at command boundaries;
   finish issued I/O and EH under device deadlines. Keep the hardware check's
   explicit cutoff. Record the current opcode and whether it was issued.
2. Recovery used full command/FIS stop, then accepted DET=3 without waiting
   for reset's initial D2H/readiness. IDENTIFY could therefore begin during
   reset. Probe and recovery also differed in their stop-failure handling.
   Use one hardreset helper; a failed stop never restarts the engine. A real
   CR/FR stop failure retains the existing containment and DMA ownership.
   Completion also read PxTFD for every protocol, losing PIO E_Status and
   the error taskfile in D2H. The new fixture exercises stale PxTFD and a
   previously consumed error IRQ as well as deferred hardware completion.

## Whole-class audit

| Entry path | Sequence and outcome |
| --- | --- |
| `host_get`, `buffers`, `sata_port_start` | Existing full stop before enabling bus mastering or programming CLB/FB; CR clears before FRE is removed, FR clears before changing addresses. Pending status now clears in donor order. Power-up enables FRE before ST. |
| `execute` error cleanup | Stop ST and prove CR idle; keep received FIS DMA and its pinned page alive. A failed stop marks the port stopped and retains its memory. Record request opcode, issue state and accumulated IRQ bits before EH reuses the slot. |
| `sata_probe` | The shared hardreset helper waits for PHY and device readiness. A failed stop contains the port without restarting it. Unsupported signatures remain unsupported. |
| `native_revalidate`, `sata_thaw` | Stop/restart the command engine only, acknowledge SError/IS, then IDENTIFY and SET FEATURES as before. No unnecessary receive-engine stop or COMRESET on a device error. |
| `native_reset`, `sata_recover` | Existing EH tries and cooldown surround the shared hardreset, identity revalidation and transfer-mode verification. A missing D2H fails reset without issuing IDENTIFY; a subsequent reset can recover. |
| `native_link_down`, `sata_down_spd_limit` | Preserve policy's speed mask; defer AHCI SPD programming until the PHY is disabled at the next hardreset. Non-AHCI register sequences remain as before. |
| `native_fence`, `sata_native_power_fence`, `sata_native_registry_idle` | Full CR/FR stop remains mandatory before MMIO/resource teardown. Failure retains pins and claims, revokes PCI bus mastering as before and blocks the fence. |
| `native_disable`, `native_contain`, `quarantine` | Existing device/channel/registry containment is retained; no restart, memory release or new panic path was added. |

The register fixture previously treated AHCI SControl as SError W1C. It now
implements ordinary SControl storage, DET transitions, reception-dependent
initial D2H, ST-falling CI/SACT retirement and deferred CR/FR completion.
The native fixture exercises the production wait callback with caller expiry
during reads, FLUSH and reset; pre-issue cancellation and the hardware-check
cutoff remain distinct.

The `ata_eh` autopsy, retry budgets, device identity checks and native
containment remain the policy boundary. No ABI/SDK or filesystem policy change
is needed. Host verification and guest rerun commands are recorded in
`build/codex/ahcieh-report.md`.

## Round 2 decisions

- Carry `native_reset`'s absolute attempt deadline through the private
  `sata_recover` interface to AHCI hardreset, PHY debounce and device
  readiness. Probe supplies its own 30-second deadline. Keep the existing
  EH attempt count, cooldown and non-AHCI mechanics. Donors: Linux v6.12
  [libata-eh.c `ata_eh_reset`](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-eh.c),
  [libahci.c `ahci_do_hardreset`](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libahci.c)
  and [libata-sata.c `sata_link_hardreset`, `sata_link_resume`](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-sata.c).
  Engine stop retains its independent hardware stop bound; a failed stop
  still prevents restart.
- Classify an ATA signature by LBA mid/high being zero, ignoring the low
  signature bytes, as Linux v6.12
  [libata-core.c `ata_dev_classify`](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-core.c)
  does. Other device classes remain unsupported; IDENTIFY serial, model and
  capacity comparisons remain the identity check after reset.
- Acquire host ownership with the existing bounded `kmutex_lock_until`
  primitive in short waits, checking caller cancellation between waits and
  after acquisition, before any guarded IDENTIFY or FLUSH. Issued commands
  and EH continue under device deadlines as in Round 1.
- The register fixture follows QEMU v9.2.0
  [hw/ide/ahci.c `ahci_clear_cmd_issue`, `ahci_port_write`](https://github.com/qemu/qemu/blob/v9.2.0/hw/ide/ahci.c):
  ERR, BSY or DRQ retains PxCI; ST falling retires CI/SACT. Device-error
  regressions must observe the retained slot at engine stop and prove it
  was retired there, rather than at command completion.
