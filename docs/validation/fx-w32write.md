# fx-w32write validation: Win32 WriteFile cost per call

Directive: `docs/directives/fx-w32write.md` (in git history). Implemented on 2026-10-31 in
`wt/fx-w32write` (the Beta integration line, fx-chainwalk rounds 1–3 included).

## Evidence

Acceptance run `4dada0fc` (`acc-quake3`, Beta image `f3fbac42`), read in place:

- 530 `[win32] syscall-slow ... name=WriteFile` records for pid 10: median 541 ms, maximum 1,170 ms, 302 s in all.
- The cost does not grow with the file: the 1st, 251st and 501st slow writes take 529, 440 and 716 ms.
- Each record has 26–604 ms `blocked_ms`, median 68 ms. The rest is kernel CPU: during the writes the setup thread's `[win32] activity` windows show about 530–860 ms of kernel time per second.
- The ATA channel runs in PIO mode (`[ata0] ... mode=pio reason=piix3_no_udma`). PIO transfers run on the `storage-io` worker, not on the setup's thread.
- The block cache held 7,161 data pages (`[mem] ledger ... owner=cache_data`), that is 57,288 slots of 512 bytes.

## Sources

**Windows 98 Resource Kit**, read in place at `/home/peronslayer/Desktop/CiukiOS/build/rskt/`:

- `wrkc10_7.htm`, "File System Management": "VFAT also supports lazy-write throughput, so applications can write immediately to the cache, and VFAT can write the information to disk later."
- `wrkc10_6.htm`, "VCACHE and CDFS Supplemental Cache": VCACHE caches information read from or written to a disk drive, in a dynamic pool sized from free memory.
- `wrkc26_4.htm`, "Optimizing File System Performance": the cache "lazy writing", and "Disable write-behind caching for all drives" (`DriveWriteBehind=0`), which "ensures that all data is flushed continually to the hard disk".
- `wrkc10_9.htm`, "Troubleshooting Disks and File Systems": with write-behind disabled, "When a program indicates that data is written to the disk, the data is on the disk".

None of them describes how VCACHE finds its dirty blocks or orders VFAT metadata.

**Dirty-block lookup in other systems:**

- **Linux 2.4 buffer cache** ([fs/buffer.c, 2.4.8 patch](https://ftp.riken.jp/Linux/kernel/v2.4/patch-html/patch-2.4.8/linux_fs_buffer.c.html)):
  - buffers sit on per-state LRU lists (`BUF_CLEAN`, `BUF_LOCKED`, `BUF_DIRTY`);
  - `write_some_buffers` starts at `lru_list[BUF_DIRTY]`, a walk bounded by `nr_buffers_type[BUF_DIRTY]`;
  - a buffer that changes state moves list (`__refile_buffer`).
- **Linux page cache** ([mm/page-writeback.c, v6.12](https://github.com/torvalds/linux/blob/v6.12/mm/page-writeback.c)):
  - writeback fetches folios by the `PAGECACHE_TAG_DIRTY` / `PAGECACHE_TAG_TOWRITE` marks (`filemap_get_folios_tag`), never by scanning clean pages;
  - `tag_pages_for_writeback` fixes the set first, "to avoid livelocking of writeback by a process steadily creating new dirty pages".

**This repository's contracts:**

- `docs/design/vfs-storage-contract.md`, f0-32 amendment, gives the order of an ordinary write: data, barrier, detached chain, barrier, EOF link, barrier, directory size and times, barrier, then FSInfo.
- `docs/design/win98-class-resource-management.md`, C2: "Until ordered asynchronous publication is reviewed and power-cut tested, retain current synchronous FAT barriers even if this prevents meeting the throughput/latency target. Report that gap rather than weakening recovery."
- `docs/validation/f0-40-reliability-audit.md` (f0-44): cache walks need a service point every 16 visits. The cache lock is a sleeping FIFO reservation held across service. Cursors must survive LRU movement, invalidation and layout conversion.

## Profile

The host model is `tests/host/fs/w32write_paths.c`. It runs the production stack:

- Win32 `w32_file_call`;
- `file_io_locked`, `description_io_locked`, `native_write_transaction`;
- `px_fat_transaction_locked`, `vfs_fat_transaction_locked`, `fat_transaction_run`, `fat_write_cursor`;
- the block cache.

The fixture is a 288 MiB FAT32 volume with 4 KiB clusters. The cache is 32 MiB: 54,360 host slots, against 57,288 in the run. The device has a volatile write cache, so only a flush makes a write stable.

Three patterns, with write sizes cycling through 64, 88, 72, 80, 66 and 86 KiB:

- **stream:** one handle, to 46 MB;
- **reopen:** per chunk, OPEN_ALWAYS, seek to the end, write, close; to 16 MB;
- **interleaved:** a 64 KiB read of an 18 MB file, the write, then two FlushFileBuffers calls (as the setup does); to 24 MB.

Per WriteFile, before the fix (all three patterns agree to within 1 %):

| Measure | Value |
| --- | ---: |
| Durable barriers (`cache_barrier_record`) | 9.16 (max 10) |
| Device flushes | 9.16 |
| Cache descriptors visited by write-back selection | 126,876 |
| Cache service points (one per 16 visits of a walk) | 8,140 (max 10,448) |
| FAT link decodes (free-cluster probes plus EOF check) | 20.8 for 19.0 new clusters |
| Sectors written: data / FAT / directory / FSInfo | 151.9 / 7.6 / 1.83 / 1.83 |
| Host CPU | 987 µs |

The pattern makes no difference:

- reopen and interleaved writes cost the same as stream;
- the last tenth of the 46 MB costs what the first did;
- the reopen cycle (open, seek, close) adds no chain walk: the px node keeps the entry's write cursor (fx-chainwalk round 3).

## Cause

**1. Write-back selection visited every cache descriptor** (`write_batch`, `src/kernel/fs/cache.c`).

- A barrier writes dirty blocks back in batches of at most 64 blocks, lowest LBA first.
- The selection first tried the 32 newest LRU slots. When those did not hold every dirty block of the device, it walked every descriptor of the cache.
- A 64–88 KiB FAT write leaves 128–176 dirty data sectors at its data barrier. So the 32-slot path never sufficed, and each batch walked all 54,360–57,288 slots: about 2.3 walks per WriteFile, 126,876 visits.
- The storage writer's dirty-age pass (`cache_writeback_tick`) walked every descriptor on each tick as well.
- **Model.** The f0-44 envelope charges 1 µs per descriptor check on the target class, so 127 ms per call. Under TCG, the observed 470 ms of kernel time per call is about 3.7 µs per visit.

**2. The Win32 relay split a WriteFile into 64 KiB native writes** (`file_call`, `src/kernel/proc/win32/files.c`).

- The relay buffer was `BLKDEV_READ_BYTES` (64 KiB) for writes as well as reads.
- Each 64 KiB chunk was a separate `file_io_locked` call, hence a separate FAT write transaction with its own five barriers.
- An 88 KiB WriteFile therefore cost ten barriers and two directory and FSInfo commits.

**Not causes** (checked):

- *Chain walks.* The append position comes from the entry's write cursor in O(1), and allocation probes start at `next_free`. The FAT link decodes per call equal the new clusters plus one EOF check, independent of the file size.
- *Per-call transaction setup.* Nine 4 KiB pages per transaction. Halved by fix 2, otherwise unchanged.
- *Directory and FSInfo commits per transaction.* They are the C2 order, kept by contract (below).

## Decision and design

**Dirty lists** (`src/kernel/fs/cache.c`, `cache.h`).

- **Lists.** A dirty slot leaves its class's clean LRU for the class's dirty list (`struct block_cache.dirty_lru[2]`), oldest dirtied first.
  - All moves go through `lru_unlink`, `lru_newest` and `lru_oldest`, which choose the list by `b->dirty`.
  - `mark_dirty`, used by `cache_publish` and `cache_write`, moves a clean slot to the tail of its dirty list.
  - `clean` moves it back as the newest clean slot, as Linux 2.4's refile does.
  - `touch` leaves a dirty slot where it is.
  - `half_deactivate` unlinks before it clears the flag.
- **Write-back selection** (`write_batch`) and the **dirty-age pass** (`cache_writeback_tick`) walk only the dirty lists:
  - selection keeps the same lowest-LBA rule, 64-block limit and busy and invalid filters;
  - a service point still comes every 16 visits;
  - `dirty_moves` counts removals from a dirty list. A walk that sees it change restarts the list. Selected slots are busy, so they are not taken twice.
  - Each walk stops at the tail it saw at the start, so slots dirtied meanwhile wait for the next batch. This is Linux's livelock rule.
- **Victim search.** `get()` searches the clean lists first, then the oldest healthy dirty slot as the last-resort synchronous eviction, as before.
- **Invalidation.** `cache_invalidate` uses the stable descriptor cursor (`scan_next`) instead of following LRU links, because `clean` moves slots between lists.
- **Counter.** `writeback_visits` counts the descriptors these walks visit.
- **Size.** No per-slot field was added. `struct cache_block` stays 56 bytes and `struct cache_page` 456 bytes on i686, eight pages per descriptor page (`_Static_assert` "i686 descriptor density"). `struct block_cache` grows by 28 bytes.

**Win32 write runs** (`src/kernel/proc/win32/files.c`).

- A WriteFile of up to `W32_WRITE_RUN` (128 KiB, 32 pages) uses one relay buffer, hence one native write and one FAT write transaction.
- Larger writes are split into 128 KiB runs.
- If 32 contiguous pages are not available, the relay falls back to 64 KiB.
- ReadFile keeps 64 KiB.
- The namespace lock was already held across the whole WriteFile. A transaction now carries at most 32 clusters of 4 KiB.

**Unchanged:**

- every C2 barrier and its order;
- the directory-entry and FSInfo publication of every FAT write transaction;
- FlushFileBuffers, close and shutdown semantics;
- the dirty budget, aging and write-back order;
- the on-disk format.

Every WriteFile still returns only after its data, chain, link, directory entry and FSInfo are on stable media.

**Not done:**

- **Deferring the directory size and FSInfo to close, flush or a lazy interval**, which is closer to VFAT's lazy writes. The C2 contract above forbids it until an ordered asynchronous publication is designed, reviewed and power-cut tested. This is the remaining gap to Windows 98: five device flushes per WriteFile. FSInfo is advisory (the storage contract: "hints are never trusted on mount"), so its final barrier is the cheapest candidate for that review.
- **A shared write cursor across descriptions.** Appends are already O(1) through the entry's write cursor. A random overwrite in the middle of a large file by a fresh description still walks from the nearest cursor; the setup does not do this.

## Measurements (host, `tests/host/fs/w32write_paths.c`)

Per WriteFile in the stream pattern. The reopen and interleaved writes match to within 1 %.

| Measure | Before | Dirty lists only | After (both) |
| --- | ---: | ---: | ---: |
| Durable barriers | 9.16 (max 10) | 9.16 (max 10) | 5.00 (max 5) |
| Device flushes | 9.16 | 9.16 | 5.00 |
| Write-back descriptor visits | 126,876 | n/a | 270 |
| Cache service points | 8,140 (max 10,448) | 229 | 214 (max 287) |
| FAT link decodes | 20.8 (max 24) | 20.8 | 20.0 (max 23) |
| FAT / directory / FSInfo sectors written | 7.6 / 1.83 / 1.83 | 7.6 / 1.83 / 1.83 | 4.3 / 1.00 / 1.00 |
| Host CPU | 987 µs | 510 µs | 444 µs |

Other figures, after the fix:

- FlushFileBuffers after a write: 1 barrier, 0 sectors, 9–22 µs.
- The reopen cycle: 5.01 barriers; the maximum of 8 is the first, creating open.

**Model of the acceptance run** (f0-44 envelope, 1 µs per descriptor check on the target class):

- selection drops from about 127 ms to 0.3 ms per call;
- at the run's TCG cost per visit, from about 470 ms to under 1 ms;
- device flushes drop from 9 to 5 per call. At the run's 4–8 ms per barrier, that is about 20–30 ms less blocked time per call.

The remaining per-call cost is the data itself:

- copying 64–88 KiB into sector images, the cache and the PIO transfer;
- the five barriers.

## Tests

**`tests/host/fs/w32write.py`** builds `w32write_paths.c` with ASan and UBSan; LeakSanitizer stays on. It is also a group of `scripts/test/host_fs_tests.sh`. It asserts, for every WriteFile of all three patterns:

- at most 5 barriers and 5 device flushes;
- at most 1,024 cache service points;
- at most 32 FAT link decodes;
- no growth from the first to the last tenth of the file;
- on return from every WriteFile, FlushFileBuffers and CloseHandle: no dirty byte in the cache and no unflushed write in the device;
- exact bytes read back for all three files and for the interleaved source reads;
- a clean `fsck.fat -n`.

**On the code before the fix,** the same test fails at its first bound: `W32WRITE stream over bound: max_barriers=10 max_flushes=10 max_service_points=10448 max_chain_steps=24` (exit 1). `--baseline` reports those figures without the bounds.

## Verification (2026-10-31, `nice -n 19`, sequential, no sanitizer setting changed)

| Command | Result |
| --- | --- |
| `python3 -B tests/host/fs/w32write.py` (LeakSanitizer on) | `PASS fx-w32write Win32 WriteFile cost per call, durable on return, exact bytes`; `fsck.fat -n` clean |
| The same, on an export of `HEAD` (`5bb8b5e2c`) with only the two new test files | exit 1 at `max_barriers=10 max_flushes=10 max_service_points=10448` |
| `bash scripts/test/host_fs_tests.sh` | `SUMMARY filesystem: groups=69 failed=0` (68 groups plus `w32write`) |
| `bash tests/host/dos/run_persistent_saves.sh` | exit 0, 57 PASS lines |
| `bash tests/host/dos/run_file_api.sh` | `SUMMARY dos-file-api: groups=7 failed=0` |
| `bash tests/host/dos/run_unified_file.sh --deice` | `SUMMARY H57: groups=17 failed=0 checks_failed=0 exit=0`; `SUMMARY dos-unified-file: groups=1 failed=0` |
| `python3 -B -m unittest tests.host.win32.test_kernel32` | OK, 17 tests |
| `python3 -B -m unittest discover -s tests/host/win32/installers -t . -p 'test_*.py'` | OK, 112 tests. 45 are skipped for missing fixtures: 29 core outputs (`make CAP= apps`), 12 Half-Life CD, 2 shareware payloads, 1 timedemo opt-in, 1 base class. |
| `python3 -B -m unittest discover -s tests/host -p test_kernel_latency.py` | OK, 16 tests. They include `F0-44 all-dirty 8 MiB cache ... PASS` and `F0-44 cache interleavings: LRU touch, forget/invalidate during selection, all pins released PASS`. |
| `python3 -B -m unittest tests.host.security.test_dos_identity` | OK, 4 tests (1 skipped by design) |
| `python3 -B -m unittest tests.host.security.test_file_enforcement` | OK, 2 tests |
| `bash scripts/test/host_kernel_tests.sh --dosvm` | `SUMMARY dosvm: groups=20 failed=0` |
| The 53 kernel units that include `cache.h`, `fat.h`, `vfs.h` or `w32_objects.h`, with the canonical i686 flags (`-O2 -Werror -Wframe-larger-than=4096`) | compile clean. `f5_probes_core.c` needs the build's generated `CIUKI_W32_*` defines, which were given placeholder values. |

Some runners set their own `ASAN_OPTIONS`; `host_fs_tests.sh` disables LeakSanitizer by its own policy.

## Open

- **QEMU and real hardware** were not run, by rule. The `acc-quake3` assertion needs the lead's acceptance run on an image with this change.
- **Five device flushes per WriteFile** remain (see "Not done").
- **The w32srv writes** (652 barrier records in the run) take the same path. They benefit from the dirty lists but were not modelled separately.
