# fx-quiesce: disk evidence after a hard QEMU quit waits for write-behind

Directive: [fx-quiesce](../directives/fx-quiesce.md). Investigation and
implementation 2026-11-27 (workstation `date` checked), on the integration head
`d1c419921` with fx-vcache. Host commands, exit codes and the QEMU runs for the
lead are in `build/codex/quiesce-report.md`.

## The failure

`acc-t23` on B6 (image `2bcc4822c3c9…`, build `d1c419921`):
`beta-download-cancel` (run `c9994644`) and `beta-download-cancel-save` (run
`ec0433fd`) pass every serial step and fail their disk check: the absence probe
finds `C:\Documents\.netsurf-ok8qs8` on the overlay.

- `c9994644/serial.log` 748–755: receive progress, `fetch ... stage=done`, three
  `[storage] barrier task=netsurf#39` records (the staging file's `fsync` in
  `ciuki_download_complete`: 342,528 data bytes, then 4,096 and 3,584
  metadata bytes), then `[netsurf] download event=cancel phase=progress` at
  guest 16,591 ms and two input lines. Nothing after: the step matched, the
  session ended and the runner sent QMP `quit` (`result.json` `cleanup.qmp_quit`).
  Host time from the cancel record to the end: about 0.1 s.
- `ec0433fd/serial.log`: the same shape for the Save dialog's Cancel
  (`download event=cancel phase=save`, after two barriers of the completed
  1,024-byte download).
- No barrier follows either cancel. Since fx-vcache an ordinary unlink
  completes on cache acceptance and the lazy writer writes it within the role
  age (desktop 1,000 ms). The quit came inside that age.

## NetSurf removes the staging file

`sdk/netsurf/port/chrome.c` `download_cancel` (progress) and the
`SAVE_DOWNLOAD` cancel path both call `download_release` →
`ciuki_download_discard` (`sdk/netsurf/port/download_store.c`): `close(fd)`
then `unlink(temporary)`, and only then write the cancel record. This is
upstream's order: NetSurf 3.11 `frontends/gtk/download.c`
`nsgtk_download_store_cancel_item` aborts the context and `g_unlink`s the file
(already cited by [fx-dlcancel](fx-dlcancel.md)). The host harness
`tests/host/netsurf/download_browser_test.c` asserts no `.netsurf-*` file at the
moment the `cancel phase=save` record is written and after the progress-cancel
sequence (`no_temporary`). So the product removes the partial file as the
Windows download manager does; there is no product defect. The overlay held the
unlinked entry because the power was cut before the lazy writer ran.

## Sources

- Windows 98 Resource Kit (owner's read-only extraction, `build/rskt`):
  chapter 10 `wrkc10_7.htm` "File System Management": VFAT "supports lazy-write
  throughput, so applications can write immediately to the cache, and VFAT can
  write the information to disk later"; `wrkc10_1.htm`: "If Windows 98 is shut
  down without going through the standard shutdown sequence, real mode Scandisk
  will be executed at the next startup"; `wrkc10_9.htm`, Disable write-behind
  caching: with it, "When a program indicates that data is written to the
  disk, the data is on the disk and not in a cache waiting to be written",
  recommended where "power failures" occur; chapter 26 `wrkc26_4.htm` ("the
  cache lazy writing"). So on Windows 98 a power cut inside the lazy-write
  interval loses accepted work; a user waits or shuts down. The runner must do
  the same, never read the disk as if the guest had shut down.
- QEMU QMP reference (installed QEMU documentation,
  `/usr/share/doc/qemu/qemu/interop/qemu-qmp-ref.html`; online
  <https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html>): `quit` —
  "Request graceful QEMU process termination"; `SHUTDOWN` — "If the
  command-line option -no-shutdown has been specified, QEMU will not exit, and
  a STOP event will eventually follow", reason `guest-shutdown` "Guest
  shutdown/suspend request, via ACPI". QEMU `system/runstate.c`
  `qemu_cleanup` (<https://gitlab.com/qemu-project/qemu/-/raw/master/system/runstate.c>):
  `vm_shutdown(); ... bdrv_drain_all_begin(); job_cancel_sync_all();
  bdrv_close_all();` — the guest stops, in-flight requests complete and the
  block backends close. Everything the guest issued is in the overlay; what was
  still in the guest's RAM (its cache) is lost: a power cut.
- fx-vcache design ([fat-metadata-write-behind.md](../design/fat-metadata-write-behind.md),
  RK10b/RK26): ordinary metadata completes on cache acceptance; role ages
  500/1,000/2,000 ms; writer housekeeping turn 250 ms (`storage_writer_wait_ms`).

## Decision

The class is every case whose verdict reads a disk the guest wrote after the
runner's hard quit, not the two download cases.

1. **Kernel record.** `[storage] writeback drained seq=N state=idle|stopped
   errors=E accepted=A tick_ms=T` (`src/kernel/fs/mount.c` `drained_publish`,
   `src/kernel/fs/cache.c` `cache_quiesce_check`). Debt is what the lazy writer
   still owes a device: dirty data or metadata, phase images, a checkpoint in
   progress (`barrier_active`) or owed (`barrier_pending`), an ordered batch or
   tail. The check and the publication happen in one hold of the cache lock,
   which every acceptance takes, and the record is a single serial-queue
   publication (`serial_write_ticket`, the queue every kernel and program line
   uses). Hence the exact property: a program whose write completed before it
   published a line is covered by any idle record after that line, because the
   record's lock hold came after the write's. The writer publishes when it
   saw debt reach zero or after any other serial line (an observer waiting
   after a line always gets one), at most once a second (the desktop age), and
   a dropped publication (full UART queue) is retried on the next pass. Shut
   Down publishes one `state=stopped` record after every volume is committed
   and detached (`storage_shutdown`); storage stays stopped for the boot.
   Serial wire only: a boot-log or black-box copy would itself be written and
   keep the cache dirty. `errors` counts devices that accepted writes and lost
   durability or hold a sticky error; a failed write keeps its block dirty, so
   no record follows it. Exactly what is claimed: everything accepted is
   written to its device, each ordered checkpoint with its device flush; a
   drive's own volatile cache after a plain eviction write is outside it, as
   on Windows 98 (KB273017, cited by fx-vcache), and QEMU's quit drains its
   block layer anyway.
2. **Runner condition** (`scripts/test/quiesce.py`, used by `run.py` at both
   stop points: an acceptance session done, a terminal probe record). Consumers
   are the overlay readers: acceptance `disk`, `disk_resize`, `selftest`,
   `dos_game`/`_dos_gameplay` trees, `_dos_calibrate`/`dos_install` installed
   trees, the Win32 installers inventory, probe `checks` and overlay `digests`,
   DOS title captures. The runner waits for an idle record after the last line
   it had seen when the observation ended (any later line also gets one), or a
   stopped record in the current boot. Bound: 30 guest seconds (guest clock
   from the record's own `tick_ms` and the other kernel stamps) against an
   expected drain of age + 250 ms + 1 s; past it the case fails closed with
   `write-behind not drained ...` and `result.json` `quiesce.status=timeout`.
   The case deadline does not cut the wait short. Unchanged: cases whose guest
   powered itself off (QMP `SHUTDOWN`, reason `guest-shutdown`, no reset
   after it), and deliberate power cuts (`crash_cut`, `crash_observation`,
   `preboot_marker`, interrupted-file checks), which are never quiesced. No
   disk check changed.

Not chosen: an explicit drain request answered by the guest. The runner has no
host-to-guest channel that does not change the machine (a key or the ACPI
power button is user input; a second serial port changes the T23 profile), and
a fixed sleep is not a condition.

## Host evidence

- `tests/host/fs/test_writeback_drained.c` (production mount/VFS/FAT/cache on
  the sparse FAT32 model; the serial wire is the two kernel entry points):
  the B6 shape (an unlink plus the cancel line: no record while cached, the
  record after the line found the entry and both FAT copies freed on the media
  at its publication); the triggers, the one-second spacing and a dropped
  publication; a refused write never reported drained and Shut Down refused;
  the Shut Down `state=stopped` record after the last file is on the media; a
  program thread and the writer thread, every record checked at publication
  against every earlier line's file on the media.
- `tests/host/test_quiesce.py`: the kernel format is the runner grammar; the
  publication sits inside the cache-lock hold and uses no sleeping or
  persisted path; the census of the suites; record ordering, boots, errors,
  the guest-time bound.
- `tests/host/test_runner.py`, `tests/host/test_acceptance.py`: through
  `run.run_case` and the scripted QEMU: the quit waits for the record (the
  overlay is read after it), a record before the last line does not count,
  timeout fails closed, a stopped record covers later lines, a Shut Down case
  is unchanged, cases without overlay verdicts never wait. The scripted guest
  (`tests/host/fake_qemu.py`) publishes the record where a disk verdict needs
  it (`"writer": true` models the writer).

## QEMU evidence (lead)

The lead runs, on the next integrated image: `acc-t23` `beta-download-cancel`
and `beta-download-cancel-save` (the B6 failures), then the class: the other
`beta-download-*` cases, `acc-quake3`, `acc-selftest`, one `acc-dos-*` and one
`acc-install-*` case. Each `result.json` must show `quiesce.status=drained`
with `record_line > reference_line`, and the serial log the record after the
last step's line. A case ending with Shut Down (for example
`acc-uninstall-win32`) must show `quiesce.status=guest_shutdown`.
