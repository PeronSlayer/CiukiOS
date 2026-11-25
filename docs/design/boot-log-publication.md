# Boot log publication and throughput (f0-34)

## Research and decision, 2026-10-16

Linux's [printk documentation](https://docs.kernel.org/core-api/printk-basics.html)
distinguishes message priority from console visibility and recommends bounded
or rate-limited diagnostics. Its [dev-kmsg ABI](https://github.com/torvalds/linux/blob/master/Documentation/ABI/testing/dev-kmsg)
overwrites complete records, retaining sequence numbers to expose loss.
CiukiOS currently overwrites individual bytes irrespective of their producer;
its one-block drain leaves a backlog below high water waiting another second.
The T23 e8dfd0cd second boot reports 24,212 dropped bytes and no surviving
five-second vm_perf CPU/share/exits/port/vector/service rows. The counters
previously counted bytes, despite the directive's description as records.

Decision: classify publications explicitly at the output boundary, evict whole
bounded records, count loss by class, and continue pressure-driven draining in
a bounded storage turn. This is CiukiOS policy, not a claim that Linux protects
these same classes. Console/UART admission and the raw black box keep their
existing independent rules.

## Contract

- `bootlog_capture`: protected boot/event record; uses the immutable prefix
  while room remains. `bootlog_capture_ring`: protected recurring evidence,
  bypassing the prefix. This includes ordinary kernel two-second summaries,
  hardware-check output, storage repairs, and five-second disk-only vm_perf
  families (`rec_diag_disk` / `rec_diag_disk_bootlog`).
- `bootlog_capture_verbose`: droppable diagnostic, always in the runtime queue.
  All `rec_diag` rows, including the verbose VM stop-time dump, use this class.
  `klog_diag` is DIAG_VERBOSE-only and droppable. Event/failure `klog` calls
  retain their protected class; USB controller mode, port/device, quarantine,
  storage stages, CSW and reset output retain their content and gating.
- The runtime payload budget remains 64 KiB, in 256 fixed 256-byte slots.
  Short records consume one slot; descriptor pressure also counts as high
  water. A formatted record fits one slot. Bulk API input uses bounded
  256-byte slices. No allocation, VFS, queue compaction or unbounded search
  occurs with interrupts disabled. Intrusive chronological and diagnostic
  lists provide constant-time eviction. A partially drained record is pinned
  until its remainder is copied, so overflow never tears a formatted record.
- On pressure evict the oldest droppable record first. A droppable incoming
  record is rejected when only protected records remain. Protected-only
  saturation rejects the incoming record and is observable: finite RAM cannot
  guarantee lossless storage through an indefinitely stalled device.
  `dropped` remains bytes for compatibility, with `dropped_protected` and
  `dropped_verbose` byte counters and separate record counters for eviction
  and refusal. Existing prefix trimming when black-box replay is attached
  remains byte-counted (there are no descriptors for that prefix).
- The first drain is immediate. Full queued batches keep the one-second
  cadence; only CPU, memory ledger/activity, SMI-register, Win32-activity
  and successful barrier statistic tails coalesce, for at most 10 seconds
  from the moment the queue stops being empty (`fx-t23noise` Amendment 1,
  [research and validation](../validation/fx-t23noise.md)). Every other
  admitted record latches an immediate drain, whatever its producer API.
  Metadata-only publication retains its five-second deadline when there is
  no queued tail; otherwise it accompanies the next data drain within 10
  seconds of the last publication. Only allowlisted statistics can enter
  the existing statistic budget; faults cannot inherit a subsystem-wide
  budget. Partial writes round to 4 KiB; full batches remain at most
  32 KiB. Explicit sync and shutdown bypass coalescing. The reserved-chain
  recovery contract still applies if publication is delayed. Reaching high
  water latches pressure until the backlog is empty; the storage task
  drains up to four aligned blocks of up to 32 KiB or 10 ms elapsed per
  call, checked between blocks. One synchronous device operation may exceed
  that elapsed budget. Each block
  retains preemption opportunities and the next storage turn retries pressure
  without a one-second delay. Raw black-box flush precedes FAT logging and
  cache writeback follows it, as in f0-25. No storage work inherits an IRQ lock.
- Sync requests snapshot both prefix and runtime stream watermarks. Removing
  newer diagnostics cannot satisfy an older protected record's watermark.
  A completed request publishes/commits before servicing a newer watermark;
  later producers cannot extend a caller's captured target.
- USB schedule/poll/latency and worker-rate details are DIAG_VERBOSE-only and
  droppable. VM audio periodic diagnostics follow the same rule; discovery,
  state transitions and IRQ-wait events keep their existing publication.
  The periodic producer is `vm/dosvm_sb16.c`; `audio/vm_source.c` only supplies
  diagnostic snapshots and has no `[vm-audio]` output to throttle.

Host models exercise both 4,000,000 and 300,000 bytes/s devices, complete
protected records under diagnostic pressure, watermark ordering and bounded
storage turns. Host evidence does not qualify throughput on physical hardware.
The FAT layout remains three 320 KiB files with a 128 KiB prefix each and the
existing 1 MiB total reservation budget. Runtime disk rotation can retire older
persisted evidence; this contract protects admission through the RAM queue.

## Amendment fx-t31-ui (2026-11-08, after the lead's review)

T23 trial img31c (`3ad8ec67`) ran 37 minutes: the 2.75 MiB log wrapped its
runtime ring once (`rotations=1`) and kept only the 128 KiB prefix and the
last 190 s; `budget_dropped_lines=2084` were `[cpu] task=` lines of stall
dumps cut at 8 per kind. Lead decision: keep the three 2.75 MiB logs
(`BOOT.LOG`, `BOOT1.LOG`, `BOOT2.LOG`: this boot and the two previous ones)
and make the dumps complete without flooding the ring: the first
`BOOTLOG_DUMP_FULL` (8) statistic windows that exceed the ordinary budget
(40 lines, 8 per kind) take the dump limits (160 lines, 80 per kind), then at
most one such window a minute (`BOOTLOG_DUMP_INTERVAL_MS`); the summary line
names the limits the window had. Unclean-mount log recovery still skips
zero sectors, but a zero run longer than the protected prefix plus one batch
ends the text, so it no longer reads every reserved sector of the three logs.
`scripts/capture_physical_logs.py` copies all three logs and `CIUKIST.LOG`.
Evidence: `docs/validation/fx-t31-ui.md`.

## Amendment fx-idlework (2026-11-20)

The acc-installers QEMU runs (image `69722789…`) wrote the disk 2-3 times a
second with the system idle. Three producers kept doing so after the desktop's
own records were removed: the empty block queue's 5 s record (each log write
dirtied the queue again, so the record fed itself), the pager's unchanged line
every 30 s and the APM cost window every 60 s, all protected lines. Now
`[storage] queue name=… depth=0/0/0 …` and its per-unit rows, `[pager] stats `
and `[apm] window calls=` are coalescible statistics (the 10 s tail is
unchanged); a queue with work waiting (`depth` not `0/0/0`) and every other
queue record still drain at once. `blkreq.c` reports a trickle of completed
requests (fewer than 16, no cancellation, timeout, refusal or limit change) at
a 10 min heartbeat; `pager.c` repeats an unchanged line only at a 10 min
heartbeat. Research and host evidence: `docs/validation/fx-idlework.md`.

## Amendment fx-t23logs D2 (2026-11-22, lead decision)

Trial upd12n boot 58 (46 minutes away from the lab) kept the minutes 0-2 and
40-46: the ring wrapped twice (`rotations=2`) and each wrap cut `BOOT.LOG`
back to its 128 KiB prefix. In the lap that survived, the DOS VM's periodic
performance families were over half of the bytes (`vm_perf_*` DATA alone 43 %
of a DOS session: about 50 rows per 5 s per VM). The boot log now covers the
whole boot:

- `BOOT.LOG` keeps its prefix and the boot's first lap. The ring then goes on
  in segment files `BOOT.L01`..`BOOT.L12` (`BOOTLOG_SEGMENT` = 2.625 MiB
  each). A segment starts with `[bootlog] segment seq=<n> ms=<uptime>` and
  holds whole records (a file ends at a record boundary). When the boot's
  segments are all used, the oldest is deleted and its name reused (oldest
  dropped first; the prefix and the first lap are never dropped).
- At activation the earlier boots' segments move with their log
  (`BOOT.Lnn` to `BOOT1.Lnn` to `BOOT2.Lnn`, `vfs_log_rotate` per name), and
  the boot's maximum is chosen from the free space: the three kept boots'
  segments take at most 1/8 of it (`BOOTLOG_SEGMENT_SHARE`), at most 12 per
  boot (34.25 MiB with `BOOT.LOG`). The segments are leaves of the same LOGS
  folder as `BOOT.LOG` (folder ID 64, `bootlog_segment_path` over
  `bootlog_path`, fx-folderids round 2): `C:/CiukiOS/System/Logs/BOOT1.L07`
  on a native layout, `C:/System/Logs/BOOT1.L07` otherwise. Below one segment's share, or when a
  segment cannot be created, the single-file wrap stays. The RAM queue and
  the prefix are unchanged.
- `ciuki-logs boot`, `boot1` and `boot2` print the log and then its segments in
  sequence order; `ciuki-areatest report` reads them in the same order. The
  `[kernel] bootlog` record adds `segments=<seq>/<max> reused=<n>
  segment_error=<e>`.
- Outside evidence collection (no selected run that has begun,
  `rec_active()`), the DOS VM's five-second banks are published for its first
  4 windows and then once a minute, its two-second `[dosvm] perf` rows for
  the first 10 windows and then once a minute, `[dos-output]` once a minute
  (cumulative counters), and the `vm_perf_*` DATA rows are droppable (the
  verbose class). Calibrations, the acceptance suite and the conformance
  battery select a run and keep every window protected at the old cadence.

The budget (12 segments per boot, the three kept boots' segments within 1/8
of the free space) was accepted by the lead on 2026-11-22 (directive
fx-t23logs, round 3, X2).

Host evidence: `tests/host/bootlog_test.c` (segments),
`tests/host/sshd/boot_segments_test.c`, `tests/host/record_runtime_test.c`,
`tests/host/contention_budget_test.c`, `tests/host/dosvm_output_serial_test.c`;
`docs/validation/fx-t23logs.md`.

## Amendment fx-accdos (2026-11-24)

The D2 cadence above is the boot log's, not the serial wire's. The
acceptance suite does not select a run: `acc-t23` boots as a normal PC (no
fw_cfg request, `rec_active()` false), so on the integration image 6c026c17
its DOS play steps saw `[dos-output]` once a minute and `[dosvm] perf` rows
only for a VM's first 20 s, and timed out (`docs/validation/fx-accdos.md`).

- Outside a selected run, the windows D2 leaves out of the boot log are
  published with `klog_wire` (`core/output.c`): the serial wire and the
  console only, with klog_periodic's droppable UART admission. The boot log,
  its network copy (`netlog_capture` through the boot-log capture) and the
  black box keep exactly the D2 cadence above.
- The serial wire therefore carries every two-second `[dosvm] perf` row and a
  `[dos-output]` snapshot a second for each DOS VM, as before D2; in a
  selected run every row also reaches the boot log, as before.
- Host evidence: `tests/host/dosvm_output_serial_test.c` (125 s quiet boot:
  1,500 wire snapshots, 36 boot-log copies), `tests/host/dosvm_perf_irq_test.c`
  (61 windows: 49 wire-only, 12 also on disk), `tests/host/serial_record_test.c`
  (`klog_wire` reaches neither the ring nor the black box), the DOSPROOF
  quiet-boot case in `tests/host/dosvm_dosproof_test.inc`.

## Amendment fx-testerlogs (2026-11-25): diagnostic logging

Startup menu choice 2 (and the L key) is now "Logged (start with diagnostic
logging)", the CiukiOS form of Windows 98's "Logged (\Bootlog.txt)"
(Resource Kit ch. 5 Table 5.15, `wrkc05_8.htm`; ch. 27 "To check whether a
specific driver is stalling the computer", `wrkc27_3.htm`). Its flags are
unchanged (`CBI_F_VERBOSE | CBI_F_DIAG_VERBOSE`, no free bit remains);
`cbi_diagnostic_logging` (boot_info.h) recognises the pair outside a test
request and `drivers_init` sets `bootlog_set_diagnostic(true)`. Then every
admitted record latches an immediate drain (no 10 s statistic coalescing) and
the storage writer writes the raw black box every 250 ms instead of 1 s.
Eviction classes and every size bound are unchanged: under saturation the
oldest diagnostics still go first, so the newest records of an early hang
survive. Host test: `tests/host/bootlog_test.c` `diagnostic_logging`.
Hardware evidence of the cadence is still to be taken.

