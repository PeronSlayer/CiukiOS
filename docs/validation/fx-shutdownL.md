# fx-shutdownL: layout selection and orderly shutdown

## Sources and implementation decision

Microsoft's [Windows 98 SE shutdown description, KB238096](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/238/096.HTM)
lists completion of pending writes and cache flushing among the shutdown
operations. The [Microsoft FAT specification, section 4.2](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
distinguishes an incomplete dismount from a hardware I/O error in FAT[1].
The Windows 98 Resource Kit was read in place in the main clone's
`build/rskt`: `wrkc05_8.htm` describes Bootlog.txt as diagnostic output;
`wrkc27_2.htm` describes automatic ScanDisk after an improper shutdown.
These sources do not specify a separate shutdown veto for a failed diagnostic
log. Continuing after a log failure is the directive's explicit policy;
it must retain error evidence and still attempt ordinary storage barriers.

The repository creates the layout-1 log directory physically under
`/CiukiOS/System/Logs`, but `storage_init` started its logical BOOT.LOG client
before `native_layout_boot` bound `/System`. Even the migration hold had a
release-to-bind race. Move settings consumption and boot-service activation
after migration and layout selection, before later named-file consumers.
Keep captures in RAM until then. Do not create fallback log directories in
the bootstrap anchor. The pagefile follows the same activation boundary.

Log failures are advisory once the log owner is retired. Preserve C:'s dirty
indication and continue ordinary commit/detach. A busy owner remains a bounded
refusal, with storage still usable. An earlier VFS `EBUSY` on a retired log is
reported as terminal `EIO` to shutdown, with its original snapshot error kept;
it must not impersonate a still-live owner and cause an infinite retry. A
deadline/cancellation during log I/O is likewise terminal after retirement.
The dirty-drive mask is latched without taking another namespace lock and
applied under the shutdown's existing bounded volume reservation. Actual volume I/O errors keep their existing
FAT/cache error handling. Once storage has stopped, the power sequence must
finish device shutdown and attempt reset/soft-off even if its final barrier
failed; it cannot return to running programs on the stopped disk.
The final raw checkpoint after a completed FAT dismount is advisory too; it
does not undo the already completed filesystem barriers or rewrite FAT after
detach. The power log distinguishes a failed terminal storage phase from a
durable one, and repeated power requests skip that completed phase.

## Early-file audit

| Client | Physical binding and lifetime |
| --- | --- |
| BOOT.LOG, BOOT1.LOG, BOOT2.LOG | Activation and rotation after views bind; one layout-selected directory and retained VFS handle through publication/commit/close. |
| Replayed boot history | Raw black-box reserved sectors, not a path; immutable replay prefix is copied into the selected BOOT.LOG. |
| CIUKIST.LOG startup profile, CIUKIDF.LOG defrag journal | Per-volume root files used by FAT/VFS, outside the relocated `/System` tree. |
| PAGEFILE.SWP | System-drive binding after views; other configured drives retain their root file; the pager retains its exclusive handle and extents. |
| Machine performance, hardware and trial settings | Loaded after layout selection; the existing marker-selected physical settings reader also supports isolated early callers. HWPROF.CFG remains pinned. |
| Boot status, loader inputs, migration selector/journal | Reserved boot-status sectors or pinned `/System` anchor paths; deliberately independent of the views. |
| Update/rollback, shell links, clock settings, accounts, registry, network settings and hardware checks/self-test | Their named-file startup follows layout selection in `core/init.c`; canonical and compatibility spellings share the same views. |

Host reproduction and exact verification results are recorded in
`build/codex/fx-shutdownL-report.md`. QEMU, image builds and hardware evidence
belong to the lead's integration phase.
