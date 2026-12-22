# Launch I/O and CPU attribution

## Optical reads

The Windows 98 Resource Kit, chapter 10 (wrkc10_6.htm and wrkc10_7.htm)
separates CDFS's supplemental cache from VFAT's VCACHE. Chapter 26
(wrkc26_4.htm) describes
CD access patterns including disabling read-ahead. Linux
[isofs directory iteration at 2687c848e578](https://github.com/torvalds/linux/blob/2687c848e578/fs/isofs/dir.c)
uses buffered directory blocks. Ciuki's fs_ro lookup already indexes a
directory once per view via readdir. ISO has no DRIVER_COLLATION fallback.
Keep that index and the generation-tagged shared block cache.

Linux v6.12 [sr_check_events](https://github.com/torvalds/linux/blob/v6.12/drivers/scsi/sr.c)
handles change detection separately from data transfers. Here ro_handle
and fs_ro_read call generation checks three times per VFS read. ATAPI
turned each into a synchronous TEST UNIT READY (TUR). Use published
readiness, generation and quarantine for cache checks. Retain the periodic
TUR, explicit requests, unit attention, error handling and eject paths.
Give queued I/O priority for one poll interval. A permanently busy peer
on the same channel could otherwise suppress change detection indefinitely.
Like Linux's [disk event worker at 2687c848e578](https://github.com/torvalds/linux/blob/2687c848e578/block/disk-events.c),
allow the check to take its turn. Once it is 1,000 ms overdue, use the
normal blocking readiness path outside the drive reservation. A fresh
binding has no deadline yet. Its first readiness check can take the same
path at late boot but must leave `poll_forced` unchanged. Completion
still depends on the channel and device. Cached bytes can reflect the last
observed medium until a change is detected. There is no periodic GET EVENT
STATUS NOTIFICATION. While a process disables media change notification
(`IOCTL_STORAGE_MCN_CONTROL`) the poll skips the slot, so the mount check
is the base's TUR again (`ata_device.mcn_off`), as NT CDFS
[`CdVerifyVcb`](https://github.com/microsoft/Windows-driver-samples/blob/main/filesys/cdfs/verfysup.c)
checks removable media on every create; a swapped disc fails the next VFS
operation instead of serving the old disc's cached data.
The [CD-ROM speed ioctl](https://github.com/torvalds/linux/blob/v6.12/drivers/cdrom/cdrom.c)
is explicit. No speed or spindle policy change is needed. Ciuki admits
caller-supplied SET CD SPEED and restores requested streaming settings
on change. Automatic START is for sense 02/04/02.

Keep the [libata SFF](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-sff.c)
CDB before bus-master start and IRQ completion. PIO still polls BSY.
Follow [on-demand read-ahead](https://github.com/torvalds/linux/blob/v6.12/mm/readahead.c)
with a small initial request and growth only across sequential accesses.
Bound the window by media, section, interleave, policy and cache space.
Linux keeps file-specific history. The ISO provider receives a record ID
and offset, so retain four recent file predictions per mount in LRU order.
Two handles on the same record still share a prediction.

Review r1 finding 4 assumed the PE pager sent individual pages to ISO.
In fact, `paged_fill` calls `file_image_backing_read`, which copies from
the window in `src/kernel/proc/fdtable.c`. On a miss, `backing_window`
aligns down to 64 KiB and reads up to 64 KiB, clipped at EOF.
Linux v6.12 confines [read-around to mmap faults](https://github.com/torvalds/linux/blob/v6.12/mm/filemap.c#L3142-L3204).
Its [buffered read path](https://github.com/torvalds/linux/blob/v6.12/mm/readahead.c#L538-L609)
distinguishes sequential access from isolated random demand. Keep forward
read-ahead for ordinary ISO reads regardless of page alignment. A cold
4 KiB header needs two sectors. A full pager window already demands 32.

The host packet fixture opens 70 files with two directory sectors, 70
data sectors and zero packets on warm repeats. Two alternating readers
each fetch 2, 0 and 8 new sectors on consecutive 2 KiB reads. A fifth
reader evicts the least recently used prediction. With the channel queue
continuously occupied, the polls at 1,000 and 1,900 ms defer and the turn
at 2,000 ms issues one TUR. A new binding serviced first at 5,000 ms
issues one TUR without increasing the channel's forced count. With media
change notification disabled and a disc swapped behind the drive, the
poll issues no packet and the next cached read returns EIO and advances
the generation (without the check it returns the old disc's bytes); once
notification is re-enabled, the next poll mounts the new disc and its warm
hits issue no TUR.

The same fixture measures READ(10) on three separate 1 MiB extents.
Counts below are commands / 2 KiB blocks.

| Access pattern | Round 2 | Forward read-ahead |
|---|---:|---:|
| Cold 4 KiB header at offset zero | 1 / 32 | 1 / 2 |
| Sequential 4 KiB reads including that header | 31 / 512 | 19 / 512 |
| 64 distinct scattered 4 KiB reads | 64 / 2,048 | 64 / 128 |
| Cold aligned 64 KiB window | 1 / 32 | 1 / 32 |
| Final aligned 64 KiB window after the preceding 4 KiB page | 1 / 18 | 1 / 32 |

The last row counts only the refill. Round 2 had already fetched its
first 14 sectors while reading the preceding page. The command started
at LBA 4974 instead of 4960. Testing at EOF prevents a shifted command
from fetching past the end of the window and concealing that difference.

The file-backed ISO replacement test exposed another lookup. reparse_step
attempted an NTFS link walk even on providers without a reparse operation.
It expired an old image in that preliminary walk and then hid the error
from stat. Keep relative path joining but leave generation validation and
lookup to the actual operation for those providers.

## FAT32

Linux v6.12 [fat_get_cluster](https://github.com/torvalds/linux/blob/v6.12/fs/fat/cache.c)
works from known chain runs, with [fatent.c](https://github.com/torvalds/linux/blob/v6.12/fs/fat/fatent.c)
reusing the current buffer. Retain the existing eight generation-qualified
runs. Learn verified consecutive links from the same 512-byte sector before
discarding the temporary copy. Bound learning by file and sector, and stop
at any discontinuity. Never keep raw FAT bytes across calls.
Keep f1-39 read-ahead through readsec for the sector itself. Limiting
each miss to one sector splits a contiguous table into separate device
commands. Measure commands at the block driver separately from fat_reads,
which counts logical sector lookups.

On the 10 MiB chain with a namespace probe before each 4 KiB demand,
the 8 MiB host cache issues 2 FAT commands at the integration base, 20
with single-sector reads and 1 with f1-39 restored. The corresponding
counts with a 2 MiB cache are 5, 20 and 1. Data commands fall from 2,560
to 563 in both sizes and stay at 563 through the metadata change.

Resource Kit chapters 10 and 26 describe dynamic caching, read-ahead and
name/path caching. The 16 to 64 KiB window is Ciuki's C4 policy. As in
Linux v6.12 mm/readahead.c, sequential consumption should advance it.
A failed cache-only probe before the blocking read currently resets the
stream. Count successful probes as consumption, leave misses to the normal
read and keep speculative data I/O in the existing worker.

## Protected-mode traps and calls

The Windows 98 Resource Kit chapter 28 (wrkc28_4.htm) describes VMM
scheduling and paging. The inherited Microsoft [DDK GPTRAP
sample](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S3188.HTM)
illustrates protected-mode fault chaining. The complete [98 DDK
site](http://www.microsoft.com/ddk/ddkdocs/win98ddk/) was unavailable
(also P02 in f0-42). These sources do not specify KERNEL32 timings.
[SEH](https://learn.microsoft.com/en-us/windows/win32/debug/structured-exception-handling)
and [GetThreadContext](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getthreadcontext)
require preserving the exception and requested state. Wine 10.0
[signal_i386.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/signal_i386.c)
walks and checks the user frame chain. Its
[Unix side](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/signal_i386.c)
separates trap translation from that dispatch. Leave both existing OS
personalities, debugger semantics, user frames and continuations intact.
Measure protected-mode traps, successful SEH and calls across threads
even without a lease. Use task CPU cycles, with the same fallback as
cpustat, and distinguish inclusive work from its subcategories. Preserve
[page protection](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotect)
and [region queries](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualquery).
Test removing duplicate stack validation, repeated same-page instruction
fetches and first-level delivery allocation.
Microsoft's [guard page semantics](https://learn.microsoft.com/en-us/windows/win32/memory/creating-guard-pages)
allow the guard to clear even on failure. In Ciuki, committing the next
guard can fail after the frame becomes writable. Recheck a failed stack
probe on loop exit before selecting the emergency stack.

Keep counting all completed events. Filter periodic reports after the
snapshot to avoid idle boot-log writes. Emit at 50 ms summed across fixed
classes and calls (inclusive counters), or 1,000 completions of any one
DB, BP, UD, GP, PF or SEH class. Always drain active windows on exit.

## Profiler and texture diagnostics

The [CRT coverage note](fx-gtaperf.md#crt-caller-sampler-coverage-lead-at-integration)
records both return sequences. Wine 9.0
[d3d9/device.c](https://github.com/wine-mirror/wine/blob/wine-9.0/dlls/d3d9/device.c)
maps internal formats to [D3DFORMAT](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dformat)
and passes FourCC through. Share the creation histogram's existing conversion.
Reserve a bounded row with [InterlockedIncrement](https://learn.microsoft.com/en-us/windows/win32/api/winnt/nf-winnt-interlockedincrement)
and publish the completed row with [InterlockedExchange](https://learn.microsoft.com/en-us/windows/win32/api/winnt/nf-winnt-interlockedexchange).
Readers skip unpublished rows. Concurrent identical warnings may use two
rows within the existing cap. No producer waits for a preempted writer.
