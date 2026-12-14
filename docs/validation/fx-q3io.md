# fx-q3io validation: FAT chain walks of random reads, and the WriteFile cost record

Directive: `docs/directives/fx-q3io.md` (in git history). Implemented on 2026-10-31 in `wt/fx-q3io`
(the Beta integration line, `ad1c9de0d`, with fx-chainwalk rounds 1–3 and fx-w32write).

## Evidence

Acceptance run `efdefe98` (`acc-quake3`, image `ee36794b`), read in place:

- **Reads.** One 512-byte `ReadFile` of `quake3.exe` decoded 11,413 FAT links in 358 ms
  (`vfs_hold ... chain_steps=11413`). The setup's 4-byte read at the end of `Q3ADemo.exe`
  decoded 11,940 links in 494 ms. A link costs 31–41 µs under TCG: each one was a block-cache
  lookup pair (`cache_read_ahead` and `cache_read`), a cache-lock pair and a 512-byte copy.
- **The volume** (read from `run.qcow2` over the base image, read only). `Q3ADemo.exe`: 11,941
  clusters, one extent. `C:\Q3Ademo\demoq3\pak0.pk3`: 46,853,694 bytes, 11,439 clusters, four
  extents. 130,541 clusters; free space was one run from cluster 97,764 before the setup.
- **Writes.** 598 `WriteFile` records of pid 10, median 539 ms, 60–90 ms blocked. The same
  median appears in run `df6b7525` (build `5bb8b5e2c`, before fx-w32write: 64 KiB relay,
  9.16 barriers per call) and in run `1853d2df` (build `a8afb0bbd`, before fx-chainwalk).
- **Other mutations cost the same.** `CreateDirectory` 353–442 ms (49–68 ms blocked),
  `DeleteFile` 291–545 ms, `RemoveDirectory` 304 ms. `CreateFile` of new files never reaches the
  250 ms slow threshold; `FlushFileBuffers` with nothing dirty takes 2 ms.
- **Where in the call.** The barriers of a write are its last 20–30 ms; the first (data) barrier
  writes 9–19 KiB of a 64–90 KiB write: the rest of the data was published and written back
  during the 450–520 ms that precede it.

## Sources

- **Windows 98 Resource Kit**, chapter 28 "File System Architecture"
  (`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_5.htm`): "The 32-bit VFAT works with a
  32-bit, protected-mode cache driver (VCACHE)"; VCACHE caches what is read from or written to a
  disk, in a dynamic pool sized from free memory. FAT sectors are ordinary cached blocks, so a
  chain step is a memory lookup. Nothing published describes a per-file cluster map in VFAT.
- **Linux VFAT**, [fs/fat/fatent.c](https://github.com/torvalds/linux/blob/master/fs/fat/fatent.c):
  `fat_ent_read()` keeps the buffer heads of the last FAT block it read; `fat_ent_update_ptr()`
  serves the next entry from them when it lies in the same block, and only otherwise reads a
  block (`fat_ent_bread`). [fs/fat/cache.c](https://github.com/torvalds/linux/blob/master/fs/fat/cache.c):
  per inode at most eight (file cluster, disk cluster, contiguous count) entries, LRU, kept while
  the inode lives; `fat_get_cluster()` walks on from the nearest one.
- **FreeDOS**, [kernel/fatfs.c](https://github.com/FDOS/kernel/blob/master/kernel/fatfs.c),
  `map_cluster()`: one position (`f_cluster`, `f_cluster_offset`) per open file; each link is
  `next_cluster()` through the buffer cache.
- **FatFs fast seek**, [f_lseek](http://elm-chan.org/fsw/ff/doc/lseek.html): a cluster link map
  of `(fragments + 1) * 2` DWORDs; no growth while the map is in use.

## Part A: decisions

1. **A walk decodes every link of the FAT sector it holds** (`link_next()`, `fat.c`), as Linux's
   `fat_ent_update_ptr()` and this tree's `fat_chain_clusters()` already do. `chain_from()` (every
   `file_cluster`/`chain_at` caller) and `read_cluster()` use it. A contiguous 46 MB chain costs
   about 90 sector fetches instead of 11,413. The held copy is dropped at each preemption point
   (one per 512 decodes of a walk), so a walk sees the FAT as per-link reads would within the same
   non-preemptible stretch. FAT12 entries that straddle two sectors and cache-only sections
   (`v->cache_only`) keep `fat_get_cluster()`.
2. **One cursor record per run of equal strides.** `read_cluster()` records each stretch once,
   the same mapping the per-link records merged into.
3. **The sparse index stays fx-chainwalk round 2's.** Each identity (`px_node`, and the legacy
   `vfs_chain` records) keeps eight verified runs and, when they do not cover the chain, one
   checkpoint per 32 clusters (`FAT_POINT_SHIFT` 5, at most `FAT_POINTS_MAX` 500 slots, 2,020
   bytes on i686). A finer stride than the directive's example of 64 fits the same 2 KiB bound.
   With decision 1 the walk that fills it is cheap, so a cold seek anywhere costs about one sector
   fetch per 128 links, and a warm one at most 32 link decodes.
4. **An append extends the identity's index** (`fat_share_append()`, called from
   `native_write_turn()`). `FAT_TX_WRITE` changes a chain only at its end (`write_span` links new
   clusters after the old tail; overwrites never relink), so runs and checkpoints stay exact for
   every index they know. The share is rebound to the new chain generation; a checkpoint table is
   copied into one sized for the new length when the stride is unchanged, otherwise dropped.

**Invalidation, unchanged and exact:** truncate and recreate (COW: new first cluster or
generation), defragmentation moves (`vfs_chain_forget`, round 3 stale nodes), unlink (node
forgotten, legacy record proof fails), remount and media change (mount key). Only the
generation-checked append path is new.

**Memory bounds (i686), unchanged:** per open large file at most one `struct fat_share`
(160 bytes) and one checkpoint table (2,020 bytes); at most 16 tables per namespace
(`PX_SHARED_POINTS`) and 8 legacy records. A walk adds 528 bytes of stack (`struct
fat_link_reader`); the kernel units of `fs`, `proc`, `proc/win32`, `core`, `vm`, `probes` and
the drivers that include filesystem headers compile under the canonical i686 flags
(`-Wframe-larger-than=4096`). The probe adds 44 bytes to `struct task` (876 to 920 bytes on
i686, still the 1 KiB kheap class).

## Part A: measurements

`tests/host/fs/q3io.py`: a 46,853,694-byte file of seeded random bytes on a 288 MiB FAT32 volume
(4 KiB clusters), as one extent, as four extents (pak0.pk3's layout) and as 179 scattered
64-cluster extents; 2,001 random 512-byte reads through one handle (the first at the end of the
file) and 600 open-seek-read-close cycles; every byte checked.

| Measure | Before (`ad1c9de0d`) | After |
| --- | ---: | ---: |
| First read at the end: cache lookups (bound 386–742) | 22,883 | 231–409 |
| Same read: FAT link decodes | 11,438 | 11,438 (from held sectors) |
| Warm reads: max cache lookups / link decodes | — (aborted at the first read) | 19–27 / 0–32 |
| Read after an append, fresh handle: link decodes | relearned from cluster 0 | 0 |

On image `ee36794b` itself (a scratch host replay over a reflink copy, deleted afterwards), the
4-byte read at the end of `Q3ADemo.exe` went from 23,891 cache lookups and 2,564 µs of host CPU to
247 lookups and 185 µs. At the run's 20 µs per lookup under TCG that is about 5 ms instead of
494 ms (a projection, not a measurement).

## Part B: the real WriteFile path and why the model missed the cost

The traced path: `w32_syscall` → `w32_file_call` → `file_call` (names buffer, a 2-page
contiguous `w32_alloc`) → relay admission (`vfs_file_wait_locked`) → `ua_pin` → relay
(`w32_alloc`: `pmm_alloc_contig` up to 32 pages and a zero fill) → `copy_from_user` →
`file_io_locked` → `description_io_locked` (policy, `w32_file_sync` object walks) →
`native_write_transaction` (busy flags, writer turn) → `px_fat_transaction_locked` →
`fat_transaction_run` (9–13 transaction pages from `pmm_alloc`) → `write_span` (preflight free
scan, data images, a non-durable publication per 16 sectors: `cache_reserve`, `get()` victim
search, `cache_publish`) → five durable publications (`transaction_publish`: guard
suspend/resume around `cache_barrier_record`) → `w32_file_changed`, `px_changed_locked` →
`w32_free`, `ua_unpin`.

What the evidence excludes:

- **Barriers and transactions.** fx-w32write halved both (9.16 → 5 barriers, 1.83 → 1
  transaction) and the median stayed at 540 ms. The barrier records of a write span its last
  20–30 ms only.
- **The relay size.** Build `5bb8b5e2c` relayed writes in at most 16 pages, the bound reads still
  use, and writes cost the same 540 ms; reads were not slow. A 128 KiB relay did not change it.
- **FAT chain walks.** The write cursor positions the tail in O(1); the cost is the same at the
  start and at the end of the 46 MB file.

What the model could not see: fx-w32write's model (and this tree's host fixtures) replace exactly
the code that is unique to the kernel: `w32_alloc` is `calloc`, the PMM is a fake, `fs_lock` is a
pthread mutex (no ticket, no `kwait_set_owner`/`donation_update` over every kernel waiter, no
`ksync_depend`), `w32_file_sync` and the section walks are absent, there is no scheduler, no
IRQ0, no `storage-writer`/`storage-io` interplay, and `memcpy`/`memset` are libc's, not the
kernel's byte loops (`src/kernel/lib/string.c`). On the real volume the same host replay costs
400–520 µs per WriteFile and 150–220 µs per CreateDirectory: at the 200× TCG ratio measured on
the cold read, the FAT/cache code accounts for at most a fifth of the 450 ms. The remainder is in code the host
cannot run, so this round makes the kernel name it.

## Part B: the evidence record

Every Win32 file call carries a stack-owned `struct cost_probe` (`ciuki/cost_probe.h`), published
in its `vfs_request` (host fixtures) and in `task->cost` (kernel). Phases are exclusive: entering
one charges the time since the last switch to the phase that was current, and nested work restores
its caller's phase. IRQ0 counts each kernel-mode tick of the caller into the current phase and
into a six-slot space-saving table of 32-byte EIP buckets, with the interrupted frame's return
address (the kernel keeps frame pointers). The PMM, the filesystem locks, `fs_service`, the
priority-donation walk and the request-scope walk count into the probe through `task->cost`.

A call of more than 250 ms publishes seven `klog_periodic` lines, at most one call per task per
4 s (`write-cost` for WriteFile, `file-cost` for any other file call); each line is under 240
bytes:

```
[win32] write-cost pid tid name action bytes result ms kernel_ms blocked_ms samples switches error
[win32] write-cost-us pid tid other setup relay pin copy admit sync turn          (µs)
[win32] write-cost-us-fat pid tid tx scan data publish barrier meta post guard    (µs)
[win32] write-cost-ticks pid tid <same 16 phases>                                 (IRQ0 samples)
[win32] write-cost-top pid tid lost=N EIP<RET:samples ...                         (most sampled first)
[win32] write-cost-pmm pid tid pmm_runs pmm_holes pmm_tentative pmm_words pmm_bits locks lock_waits yields donations scopes
[win32] write-cost-cache pid tid lookups victim_searches victims evict_sync inline_batches tx publishes barriers barrier_bytes
```

Phases: `setup` (names buffer, path copy), `relay` (`w32_alloc`/`w32_free`), `pin`, `copy`,
`admit` (relay admission and namespace lock), `sync` (section coherence), `turn` (busy flags and
writer turn), `tx` (FAT transaction setup and the operation's own FAT work), `scan` (free-cluster
preflight), `data` (a write's data images; a ReadFile's FAT read), `publish` (reservation and cache publication), `barrier`
(`cache_barrier_record`), `meta` (chain, link, directory, FSInfo), `post` (change notification),
`guard` (transaction guard enter, claim, suspend/resume, retire), `other` (the rest).

A task whose file calls total at least 500 ms in a 4 s window also publishes
`[win32] file-cost-window pid tid start_ms end_ms calls ms max_ms kernel_ms chain_steps fat_reads
lookups barriers`, for workloads of many calls under the slow threshold (Quake III's reads).
`[storage] vfs_hold` and `[win32] read` now also report `fat_reads` (FAT sectors fetched by chain
walks).

## Existing tests that measured the per-link cost

Three host checks used FAT-sector lookups as their proof that a chain was walked, or modelled only
`get_copy` decodes. Their invariants are unchanged; the proofs now use what the walk still does:

- `tests/host/fs/test_cluster_cursor.c`: a retired (append) or forged cursor is shown not to be
  followed by the read evidence's link decodes (`chain_steps >= 50`, `>= 40`, `>= 41`) instead of
  FAT lookups; the cursorless f3-51c baseline is still quadratic (the full pass costs more than
  2.5 times the half pass, measured 3.06) and still dearer than the cursor (at least twice), no
  longer 50 times (39,763 against 6,673 lookups; it walked from cluster 0 one fetch per link
  before).
- `tests/host/dos/chainwalk_logical_test.c` (fx-fatwindow negative control): a logical provider
  without a FAT window still decodes 12,723 links but reads 74 FAT sectors, not one per link; the
  check is `chain_steps >= links-1` and reads `<= fat_sectors + links/512 + 2`.
- `tests/host/test_kernel_latency.py` (F0-44 bounded cached walks): each `link_next()` decode is
  charged like a `get_copy()` decode (1 µs model), so the 2 ms preemption-span and 110 % work
  bounds still apply to the new decode path.

## Round 2: kernel memcpy, memmove and memset

Lead decision of 2026-10-31 (after round 1): replace the kernel's byte loops now.

### Evidence

`src/kernel/lib/string.c` copied and filled one byte per loop iteration. In `VMM.ELF` of image
`ee36794b`, `memcpy` is `movzbl; movb; incl; cmpl; jne`: five instructions per byte. Every
512-byte sector copy (`cache_read`, `cache_peek`, `cache_publish`, transaction images), every page
zeroing (`fs_page_alloc`, relays) and every structure copy the compiler emits goes through it.

### Sources

- **Linux i386**, [arch/x86/include/asm/string_32.h](https://github.com/torvalds/linux/blob/master/arch/x86/include/asm/string_32.h):
  `__memcpy()` is `rep movsl` for `n/4` dwords followed by `rep movsb` for `n&3` bytes;
  `__memset_generic()` is `rep stosb`. [arch/x86/lib/memcpy_32.c](https://github.com/torvalds/linux/blob/master/arch/x86/lib/memcpy_32.c):
  `memcpy` and `memset` call them; `memmove` copies upward when the destination is below the
  source and downward otherwise. Linux relies on the C ABI's DF=0 and clears DF on kernel entry.
- **Intel SDM**, Vol. 1, §7.3.9.3 "Fast-String Operation": from the P6 family, `rep movs`/`rep stos`
  may move whole cache lines when the operands are aligned (8 bytes on the Pentium III), the
  operation ascends, ECX is at least 64, source and destination do not overlap by less than a
  cache line (32 bytes on P6), and the memory type is WB or WC. Otherwise each element is moved
  as the architecture defines. Neither mode changes the architectural result.
- **This tree.** `isr.asm` and `entry.asm` execute `cld`; `ata.c` and `swdib.c` already use
  `cld; rep insw/outsw/movsl/stosl`.

### Decisions

1. **i686 only.** The new routines are under `#if defined(__i386__)`; every other build of
   `string.c` (the x86-64 host tests that include it: `kernel_lib_test.c`, `desktop_test.c`,
   `fatal_test`) keeps the byte loops unchanged. Host builds of kernel units otherwise use libc.
2. **Copies and fills of 32 bytes or more:** align the destination to 4 bytes with `rep movsb`
   (`rep stosb`), then `rep movsl` (`rep stosl` with the byte replicated), then a `rep movsb`
   (`rep stosb`) tail. Below 32 bytes an ascending unaligned-dword C loop plus a byte tail: on the
   host, `rep` start-up made a 16-byte copy cost 9.5 ns against 4.3 ns for the old loop; the dword
   loop costs 2.3 ns.
3. **Identical results for every input.** An ascending copy whose destination is below its source
   reads each source byte before any store can reach it, so the dword path equals the old byte
   loop for that overlap too. For the one case where they differ, memcpy with the destination
   inside the source (undefined for memcpy), memcpy keeps the old ascending byte loop, so a caller
   that relied on it sees the same bytes. memmove copies downward, for a destination above an
   overlapping source, with a C loop (the bytes above the last whole dword, then dwords from the
   top), not `std`.
4. **DF.** Every path that runs a string instruction begins with `cld`; nothing sets DF, so an
   interrupt or a fault taken anywhere inside sees DF=0, and every caller gets DF=0 back.
5. **Integer only.** No MMX, SSE or x87; the object contains no `call`, `std` or vector
   instruction (checked with `llvm-objdump`), so the compiler did not turn a loop back into a call.
6. **Other copies.** The boot loader (`src/boot/ciukldr`) is assembly and links no C library.
   ACPICA, lwIP and jitterentropy declare and use the kernel's routines. `src/com/media.c` and
   `src/probes/desktop_v3/peer.c` define their own `memcpy` for separate binaries (a DOS driver, a
   user payload) and are unaffected. `__builtin_memcpy`/`__builtin_memset` users
   (`bootstat.h`, `acpi/seam.h`) still resolve to these routines.
7. **Access width.** Copies of 32 bytes or more now use dword accesses. Device memory that accepts
   only byte cycles would notice; a search for `memcpy`/`memset` on named framebuffer, VGA or MMIO
   apertures in `src/kernel` found none (`swdib.c` and the ATA driver use their own string
   instructions). This is the one behaviour a caller could observe.

### Host test

`tests/host/kernel_string_test.c` (in `scripts/test/host_kernel_tests.sh`), built with `-m32`
so the kernel's i386 code runs, ASan/UBSan on:

- memcpy, memmove and memset at every source and destination alignment 0..7, every size 0..300,
  64 KiB and 1 MiB, with 64 guard bytes on both sides, against the former byte loops;
- memmove with the destination 1..9 bytes above and below the source and far overlaps (±4 KiB),
  at sizes 0..300 and near 64 KiB and 1 MiB; memcpy on the same overlaps equals the old loop;
- return values, and EFLAGS.DF clear after every call: 289,801 checks.

Three injected faults (a lost tail byte, a wrong downward step, a wrong fill value) each fail it.

Host micro-benchmark (`--bench`, unsanitized `-O2 -m32`, user mode on this workstation: not TCG,
not a Pentium III), nanoseconds per call, old byte loop → new:

| Bytes | memcpy | memmove | memset |
| ---: | ---: | ---: | ---: |
| 16 | 4.3 → 2.3 | 4.3 → 2.9 | 3.5 → 1.0 |
| 64 | 12.8 → 9.2 | 13.3 → 10.1 | 7.4 → 6.8 |
| 512 | 99.1 → 17.9 | 95.5 → 18.7 | 57.8 → 16.2 |
| 4,096 | 767 → 40 | 749 → 41 | 464 → 37 |
| 65,536 | 12,545 → 996 | 13,861 → 952 | 6,814 → 459 |
| 1,048,576 | 206,754 → 18,492 | 225,155 → 18,552 | 111,096 → 9,109 |

A misaligned destination (dst+1) costs the same. In instructions, a 512-byte sector copy was
2,560 executed instructions (5 per byte); it is now about 25 plus 128 `movsl` iterations.

## Verification

See `build/codex/fx-q3io-report.md` for commands and results.
