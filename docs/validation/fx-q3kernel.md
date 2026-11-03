# fx-q3kernel validation: kernel CPU of the Quake III installer's file calls, klog precision

Directive: `docs/directives/fx-q3kernel.md`. Implemented on 2026-11-03 in `wt/fx-q3kernel`
(from `wt/beta-img14`, `791a16feb`).

## Evidence

acc-t23 on beta-img14 (std `967da7d1`), run `5820ad31`, read in place
(`/home/peronslayer/Desktop/CiukiOS-wt-beta-img14/build/test-runs/acc-t23/5820ad31/serial.log`).

- **Installer gaps (pid 10).** `[win32] file-cost-window` 307,460–311,462 ms: 1,163 calls,
  3,049 ms, `kernel_ms=2180`, 14,207 cache lookups, 909 FAT links, 141 barriers. The
  windows from 315 to 348 s are alike: 700–1,060 calls, 1,402–2,000 ms of kernel CPU and only
  16–40 barriers per 4 s. Each installed file costs one barrier set of 7–8 barriers
  (`[storage] barrier` 512/1024/512/19456/1024/512/512/0 bytes) about every 2 s. So the
  kernel time is spent in the many calls between files, at about 1.9 ms each, not in
  barriers.
- **The ReadFile phase (73–93 s).** About 1,130 ReadFile calls a second at 0.60–0.65 ms of
  kernel CPU each, one lookup and no FAT link per call (`calls=4824 ms=3069 kernel_ms=2919
  lookups=4711`).
- **The game gap (pid 15, 389.8–395.5 s).** 2,681 file calls in 4 s at 0.52 ms each
  (`kernel_ms=1402`), one lookup per call. One `VirtualAlloc` of 42 ms is the longest call
  in one window.
- **Where a small call's time went.** No call in run `5820ad31` crossed the 250 ms per-call
  record. The per-call breakdowns of the same installer on beta-img7, 10 and 11
  (`41327ee0`, `61ad9735`, `c2636230`, read in place) show it:

  | Record | Value |
  | --- | --- |
  | `write-cost-us` `setup=` (the names buffer) | 433–724 µs on every call (one 8,893 µs) |
  | `write-cost-us` `relay=` (a WriteFile's relay) | 433–485 µs |
  | `write-cost-pmm` | `pmm_runs=2 pmm_words=1464–1466` per WriteFile; `pmm_runs=1 pmm_words=732` per CreateDirectory |

  Each contiguous PMM run skipped 732 occupied bitmap words, each word in its own IF-clear
  section (`pushf; cli; popf`), about 430 µs under TCG. The beta-img14 ledger snapshot at
  313,719 ms shows the occupied prefix this skips: zone 2 has 24,456 of 126,944 pages in
  use (cache 7,161 + 927 + 136, user 6,781 + 7,165, PFN descriptors 768, heap 887 and
  others).
- **klog.** `peer=6:%.15s` in every `[win32] activity` record with a peer. `kvsnprintf`
  had no precision: `%.15s` printed `%.` and left `15s` as text. Worse, it did not consume
  its argument, so every later field of such a record would have read the wrong argument.

## Kernel time per call: where it goes

### Host replay

`tests/host/fs/q3kernel.py` and `q3kernel_paths.c` replay the installer's call kinds over
the production Win32 `files.c`, the POSIX/VFS layer, the cache and FAT. The volume is a
288 MiB FAT32 image with 4 KiB clusters. The data is a 6 MiB seeded archive, no game bytes.
For each of 48 files the replay makes:

- two CreateDirectory calls on existing folders and one GetFileAttributes probe;
- a SetFilePointer, two 512-byte ReadFile calls and then 2,600-byte ReadFile calls of the
  archive;
- CreateFile (CREATE_ALWAYS), one WriteFile of the whole file (2–40 KB), FlushFileBuffers,
  SetFileTime, CloseHandle and SetFileAttributes.

It measures the cost probe's phases, cache lookups, barriers, FAT transactions and zeroed
pages. It also counts the allocations the kernel serves with a contiguous PMM run
(`w32_alloc` above `KHEAP_MAX_REQUEST`, 2,040 bytes). The host times are libc and ASan
times. The PMM, the IF-clear sections and the ledger are kernel-only, so the counters carry
the comparison.

| Call | Host µs | Contiguous runs, before → after | Lookups | FAT tx | Zeroed pages | Barriers |
| --- | ---: | :---: | ---: | ---: | ---: | ---: |
| CreateDirectory (exists) | 92 | 1 → 1 | 4.0 | 3 | 6 | 0 |
| GetFileAttributes (absent) | 115 | 1 → 1 | 7.6 | 3 | 6 | 0 |
| SetFilePointer | 4.0 → 2.5 | 1 → 0 | 0 | 0 | 0 | 0 |
| ReadFile 2,600 B | 19.0 → 17.8 | 2 → 1 | 2.0 | 0 | 0 | 0 |
| ReadFile 512 B | 9.5 → 7.9 | 1 → 0 | 2.0 | 0 | 0 | 0 |
| CreateFile (new) | 627 | 1 → 1 | 89 (max 153) | 11 | 36 | 4 |
| WriteFile (whole file) | 278 → 264 | 2 → 1 | 57 | 1 | 9 | 4 |
| FlushFileBuffers (clean) | 18 | 1 → 0 | 0 | 1 | 1 | 1 (empty) |
| SetFileTime | 112 → 111 | 1 → 0 | 3 | 1 | 9 | 1 |
| CloseHandle | 0 (2.8 CPU) | 0 → 0 | 0 | 0 | 0 | 0 |
| SetFileAttributes | 334 → 332 | 1 → 1 | 18 | 7 | 21 | 1 |
| **All 820 calls** | | **1,063 → 531** | | | | |

### The directive's categories

- **Handle setup.** On every call, `file_call` allocated a 4,414-byte names buffer: three
  `FS_PATH_BYTES` strings and two `CIUKI_PATH_MAX` strings. That is a two-page
  `pmm_alloc_contig` and an 8 KiB zero fill, also for calls on a handle, which name no path.
  This was the single largest cost of a small call: 433–724 µs under TCG.
- **Pin and copy.** `ua_pin` and the copy itself cost 6–77 µs under TCG
  (`write-cost-us pin= copy=`). The relay of a transfer above 2,040 bytes is a second
  contiguous run, 433–485 µs under TCG.
- **Path lookup.** About 1 FAT lookup transaction per path component; each one is a
  zeroed transaction page plus a zeroed read-record page. Under TCG this costs about as much
  as an ordinary small call. It is unchanged here (see "Not changed").
- **FAT allocation and directory entry update.** CreateFile of a new file makes 11
  transactions, 36 zeroed pages and 89 lookups, and its lookups grow with the directory. It
  is 1 per installed file, about one every 2 s in the trial, so it is not the gap.
- **Cache publish and barriers.** In the gap windows: 16–141 barriers per 4 s against
  700–1,163 calls. In the host replay, the barrier phase is 79 µs of a 264 µs WriteFile.
  Barriers are not the kernel CPU of the gaps.

## Sources

- **C11**, 7.21.6.1 "The fprintf function" ([N1570](https://port70.net/~nsz/c/c11/n1570.html#7.21.6.1)):
  - flags `-` and `0`, a field width and a precision, each either a decimal number or `*`
    taken from an `int` argument;
  - a negative `*` width is a `-` flag with a positive width, and a negative `*` precision
    is as if omitted;
  - for `s`, the precision is the maximum number of bytes written, and the array needs no
    terminator when the precision is no larger than the array;
  - for `d`, `i`, `u` and `x`, the precision is the minimum number of digits, and with a
    precision the `0` flag is ignored.
- **Linux**, [lib/vsprintf.c](https://github.com/torvalds/linux/blob/master/lib/vsprintf.c)
  `string()`/`format_decode()`: the kernel's own `printk` implements string precision the same
  way. It reads at most `precision` bytes, and `%.*s` takes the precision from the
  arguments.
- **Linux bootmem**, [mm/bootmem.c (v3.10)](https://elixir.bootlin.com/linux/v3.10/source/mm/bootmem.c)
  `alloc_bootmem_bdata()`: a first-fit bitmap allocator that keeps `hint_idx`, the end of
  the last successful allocation, and starts the next search there. It falls back to the
  start of the map only when the search from the hint fails, and frees move the hint back.
  CiukiOS's single-page `alloc_zone()` already worked that way. `alloc_run()` did not.
- **Linux names cache**, [fs/namei.c](https://github.com/torvalds/linux/blob/master/fs/namei.c)
  `getname_flags()`: a path syscall copies its name into a `names_cache` slab object. A
  syscall on a file descriptor (`read`, `write`, `lseek`, `fsync`) takes no name buffer.
- **VirtualAlloc**, [Microsoft: VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc):
  `MEM_COMMIT` "allocates memory charges (from the overall size of memory and the paging
  files on disk) for the specified reserved memory pages", and physical pages are allocated
  only on first access. The charge is a property of the range.
  [Linux mm/mmap.c](https://github.com/torvalds/linux/blob/master/mm/mmap.c) `mmap_region()`
  charges a whole private writable mapping with one `security_vm_enough_memory_mm(mm,
  charged)` call, which leads to `__vm_enough_memory()` in
  [mm/util.c](https://github.com/torvalds/linux/blob/master/mm/util.c).
- **Windows 98 disk model**, f0-42 contract C2 (`docs/design/win98-class-resource-management.md`):
  "retain current synchronous FAT barriers even if this prevents meeting the
  throughput/latency target", until ordered asynchronous publication is reviewed and
  power-cut tested. The Resource Kit material it cites (P29: `DriveWriteBehind`, the normal
  commit API writes before returning) does not specify VFAT publication ordering.

## Decisions

### 1. Contiguous PMM runs start at the zone hint (`src/kernel/core/pmm.c`)

`alloc_run()` used to search from the zone base and skip the occupied prefix one bitmap
word at a time, each word inside its own `irq_save`/`irq_restore`. It now works as follows:

- **Where the search starts.** The search starts at `hint[zone]`, the single-page
  allocator's hint. `alloc_zone()` advances the hint past used pages only, and `pmm_free()`
  moves it down to any page it frees, so the first fit is at or above it.
- **A stale hint.** A second pass covers `[base, hint)` when the first finds nothing. An IRQ
  free between two 32-page chunks of a running `alloc_zone()` scan can leave a free page
  below a raised hint, so the second pass is needed. A run is therefore never refused that
  the old search would have found.
- **The word skip.** The skip reads the bitmap word with a relaxed atomic load and no
  IF-clear section. An aligned 32-bit load is atomic on x86, and on this uniprocessor kernel
  the only other writers are IRQs. The skip is only a hint: the reservation that follows
  still tests and sets every page with IF clear. A page freed after the read is simply not
  chosen. A page taken after the read blocks the run, which then rolls back as before.
- **Unchanged.** The first-fit result in the normal case, alignment, zone order (NORMAL,
  then DMA), the bounded 32-page reservation chunks and the accounting.

This fixes the whole class: every `pmm_alloc_contig()` and `pmm_alloc_dma_run()` caller,
which includes the Win32 relays, find tables, process-creation buffers, section tables and
mount workspaces.

### 2. A Win32 call on a handle allocates no names buffer (`src/kernel/proc/win32/files.c`)

These calls name no path, so `file_call()` no longer allocates the 4,414-byte names buffer
for them: ReadFile, WriteFile, SetFilePointer, SetEndOfFile, FlushFileBuffers, LockFile,
UnlockFile, COM controls, FindNextFile, and GetFileInformation and SetFileTime by handle.
Their path fields were never used by those actions, and they are no longer parsed. Path
calls keep the buffer. With decision 1, its two-page run now costs a few bitmap words.

### 3. One commit admission per range (`src/kernel/proc/uaddr.c`)

- **The defect.** `reserve_pages()` called `ledger_commit(MM_USER_PRIVATE, 1)` for every
  page it committed. `ledger_commit()` recomputes the whole commit capacity, a sum over
  every zone and owner, with IF clear. A 56 MiB `VirtualAlloc(MEM_COMMIT)` therefore made
  about 14,000 such sums.
- **The fix.** `reserve_pages()` now counts the range's uncommitted object slots under the
  caller's mutation pin and makes one admission for all of them (`commit_admit()`).
- **Beyond RAM.** The pager is asked to grow, and admission is retried after every growth,
  as the per-page path did.
- **Leftovers and failures.** A slot found uncommitted beyond the count is still admitted on
  its own. A grant left over is returned with `ledger_promise()`. A refusal happens before
  any slot changes, so the result is the same all-or-nothing as before.
- **Unchanged.** Physical pages are still allocated only on first touch.

### 4. klog precision (`src/kernel/lib/fmt.c`)

The formatter now implements, per C11:

- the `-` and `0` flags, a width and a precision, decimal or `*`;
- `%i`, as `%d`;
- string precision, which reads at most that many bytes;
- integer precision, the minimum number of digits.

An unknown conversion prints its whole specification and still consumes no argument. Width
and precision are capped at 65,535, so a hostile `*` costs bounded work.

The only kernel call site with a string precision is the `[win32] activity` record
(`syscall.c`, `peer=%u:%.15s`). It is correct as written, and `process.name` is 32 bytes.
`scripts/test/acceptance.py` treated the literal `%.15s` from older images as a peer name.
It now ignores a name that starts with `%` and names the peer by its pid
(`IPCReceive@6`).

### 5. The window record names the remaining kernel time (`files.c`, `w32_objects.h`)

A `[win32] file-cost-window` record now comes with four more lines. They cover the same
4 s window and are emitted only when it is (≥500 ms of file calls):

- `file-cost-window-us` and `file-cost-window-us-fat`: µs per cost phase, summed over the
  window's calls;
- `file-cost-window-ops`: calls per action;
- `file-cost-window-work`: PMM runs and the bitmap words they skipped, filesystem locks,
  donation-walk visits and request-scope visits.

The window sums live in `struct w32_thread` (196 more bytes per Win32 thread on i686), not in
`struct task`. Each line is under 240 bytes at the largest field values.

### Not changed: lazy writes and batched directory updates

The directive asks for Windows 98/ME-style lazy writes, no per-call barrier on an ordinary
write, and directory updates batched at close or flush. It also asks to keep the durability
rules of the existing contracts. C2 of the f0-42 contract keeps synchronous FAT barriers
until ordered asynchronous publication is reviewed and power-cut tested, and `w32write.py`
checks that WriteFile is durable on return. Both requests cannot be met together.

The evidence also shows that barriers are not the gaps' cost: there are 16–141 per 4 s
against 700–1,163 calls, and the barrier phase is a third of a WriteFile in the host
replay. So durability is unchanged, and the lead has to decide on it (see the report).

The other costs left in place:

- the FAT lookup transaction per path component, with its two zeroed pages;
- the donation walk over every kernel waiter on each lock operation (about 68 visits per
  lock on beta-img11).

The new window records will show their share under TCG.

## Tests

| Test | What it proves | On the old code |
| --- | --- | --- |
| `tests/host/fs/q3kernel.py` (in `host_fs_tests.sh`, group `q3kernel`) | per call kind: no contiguous run on a handle for ≤2,040 bytes; one for a larger transfer's relay or a path call's names; no barrier without a mutation; C2 barrier sets kept; a 2.6 KB read ≤16 lookups; every byte read back; `fsck.fat` clean | fails: `!costs[none[i]].max_runs` (1,063 runs against 531) |
| `tests/host/pmm_contig_test.c` (in `host_kernel_tests.sh`) | after a 10,000-page prefix, a run skips ≤2 words in ≤3 IF-clear sections; the same first fit; a refilled hole; a stale hint still finds the run below it | fails 5 checks: 314 IF-clear sections, 312 words |
| `tests/host/pager_test.c` `commit_batch()` | a 4,096-page commit moves the ledger 2 times; recommit charges only the missing pages; a refusal admits nothing; all commitment returns at exit | fails: 4,097 ledger updates |
| `tests/host/klog_format_test.c` via `tests/host/test_klog_formats.py` (in `host_kernel_tests.sh`) | 391 comparisons with libc `snprintf`, an unterminated 16-byte name under ASan, argument alignment after a precision, bounded `*`; every format literal in `src/kernel` uses only implemented conversions | fails 266 of 391 |
| `tests/host/test_acceptance.py` `test_blocked_split_ignores_an_unformatted_peer_name` | `peer=6:%.15s` is `IPCReceive@6` | fails: `IPCReceive@%.15s` |

See `build/codex/fx-q3kernel-report.md` for the suite results.
