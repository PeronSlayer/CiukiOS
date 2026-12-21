# Launch I/O and CPU attribution

## Optical reads

The Windows 98 Resource Kit, chapter 10 (wrkc10_7.htm) separates CDFS's
supplemental cache from VFAT's VCACHE. Chapter 26 (wrkc26_4.htm) describes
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
Give queued I/O priority at poll admission. A packet already on the wire
must finish. Cached bytes can reflect the last observed medium until a
change is detected. There is no periodic GET EVENT STATUS NOTIFICATION.
The [CD-ROM speed ioctl](https://github.com/torvalds/linux/blob/v6.12/drivers/cdrom/cdrom.c)
is explicit. No speed or spindle policy change is needed. Ciuki admits
caller-supplied SET CD SPEED and restores requested streaming settings
on change. Automatic START is for sense 02/04/02.

Keep the [libata SFF](https://github.com/torvalds/linux/blob/v6.12/drivers/ata/libata-sff.c)
CDB before bus-master start and IRQ completion. PIO still polls BSY.
Follow [on-demand read-ahead](https://github.com/torvalds/linux/blob/v6.12/mm/readahead.c)
with a small initial request and growth only across sequential accesses.
Bound the window by media, section, interleave, policy and cache space.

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
