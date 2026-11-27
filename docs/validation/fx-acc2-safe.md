# Safe Mode Restart: final serial drain and firmware reset

Research checked on 2026-10-29 before implementation (directive
`fx-acc-round2`, part B).

Run `5e363ccb`, image
`7d71f0d5dd8c8e0ba8206e3719325eed2fa2d906042445171d6e581ab5f67394`:
serial lines 309–311 end session 1 with reason 3; line 313 requests reboot;
line 316 completes pager shutdown; line 317 completes C: durability with
`result=0 incomplete=0 accepted=10874 durable=10874`. QMP then records two
guest resets at 1793277774.244371 and 1793277774.280166. The second reset
consumes an unarmed event and fails `s1-power`. The reset-stage line is absent.

Primary sources and repository comparison:

- [Microsoft ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex):
  Restart completes shutdown before restarting; ordinary shutdown flushes file
  buffers and stops processes. The production session/storage sequence already
  does this. The local Windows 98 Resource Kit `wrkc10_1.htm`, File System
  Features, also distinguishes the normal shutdown sequence from an improper
  shutdown that requires ScanDisk. The private text is not copied here.
- [TI TL16C550D datasheet, LSR bits 5–6, page 37](https://www.ti.com/lit/ds/symlink/tl16c550d.pdf):
  THRE permits a FIFO refill; TEMT covers the hardware FIFO and shift register.
  Neither observes the software queue. `kernel_reboot` polls only TEMT, while
  `serial_write_ticket` queues records for IRQ transmission. Consequently reset
  may discard the final records even with TEMT set. Decision: after shutdown
  and its checkpoint, drain the existing software cursor and then TEMT with
  finite polling, UART IRQ excluded, without entering panic mode or resetting
  the FIFO. Use this before both ordinary and PCI-only reset.
- [SeaBIOS 1.16.3 reset entry](https://github.com/coreboot/seabios/blob/rel-1.16.3/src/romlayout.S#L556)
  routes a completed POST to resume;
  [handle_resume32 / tryReboot](https://github.com/coreboot/seabios/blob/rel-1.16.3/src/resume.c#L114)
  turns a soft reboot into a hard reboot. This explains the closely spaced
  pair as a firmware follow-up, not evidence of incomplete storage shutdown.
  `run.py:unexpected_resets` already permits one such follow-up after a host
  reset. Decision: acceptance also permits one timestamped guest follow-up
  within 3 seconds after an armed, shutdown-record-backed guest reset, before
  a new loader boot. It remains an observation, not another requested restart;
  missing records, unarmed resets, further resets and later-boot resets fail.

Keep the case's session, durability and reset-stage predicates. Restart does
produce the reset-stage record by design. `[storage] shutdown requested` and
`[storage] shutdown complete` are deliberately disk-blackbox-only captures in
`storage_sync`, not serial records that this step should require.

Host verification and remaining runtime validation are recorded in
`build/codex/fx-acc2-safe-report.md`. The lead must rerun the full acceptance
case, including normal Restart and ACPI shutdown, on a newly built image.
