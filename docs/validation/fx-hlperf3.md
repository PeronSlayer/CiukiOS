# fx-hlperf3 validation: swap growth per load, per-call page buffers, USER32 lookups

Directive: `docs/directives/fx-hlperf3.md` (2026-12-20). Base 49b263bdc (fx-hlperf2
round 1). Host tests only; no QEMU or image build in this lane. Report:
`build/codex/hlperf3-report.md`.

## Evidence (T23 boot 197)

Only counts from the private trial log are quoted.
- First Half-Life load: eight growths of one 16 MiB extent, 506-960 ms each, 8.9 s
  in all; two commits waited 295 and 565 ms (from the directive).
- `[prof]` records for hl.exe (pid 140), whole run: 10712 samples, USER32 1439
  (13.4 %). The directive's 16.7 % refers to the level-transition windows. The
  USER32 hot spots by RVA (USER32.dll link map of the trial build):

| RVA | Function | Samples |
| --- | --- | --- |
| 0x7ac00 | `u32_root` | 608 |
| 0xbc740 | `w32_copy` | 213 |
| 0x7abc0 | `u32_window` | 205 |
| 0x36040 | `primary_inputs_changed` | 99 |
| 0xbc7c0 | `w32_fill` | 74 |
| 0xbc880 | `w32_put16` (from `surface_carry`) | 53 |
| 0x2b900 | `compose_peer` | 42 |
| 0x2cd80, 0x2cc40, 0x2cdc0 | `u32_display_cache` | 50 |
| 0x22040 | `surface_carry` | 19 |

- `[3d] vm` for pid 140: 95 windows, `runtime` 56841, small (≤ 64 KiB) 476, large
  266. After fx-hlperf2's wait fix the per-call page temporaries left in the game's
  hot paths were rare in this trial; the class audit below removes the rest that
  games reach.
- hl.exe opened WIN.INI 172 times; GDI32's `display_dpi` reads
  `GetEnvironmentVariableA("USERPROFILE")` about once a second while text is drawn.

## 1. Swap growth: one growth per load

Sources:
- Windows 98 Resource Kit, ch. 26 "Optimizing the Swap File" (`wrkc26_3.htm`):
  "The Windows 98 swap file is dynamic, so it can shrink or grow based on the
  operations performed on the system and based on available disk space." No step
  is documented; ch. 28 "Windows 98 Swap File" (`wrkc28_8.htm`) adds only the
  Minimum/Maximum settings.
- Windows 95 DDK, `PageFile_Grow_File`
  (https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34A7.HTM): the paging file grows
  by the number of pages the caller asks for, in one call.

Decision (`core/pager.c`, `fs/pagefile.c`, `ciuki/pager.h`; design in
`docs/design/boot-memory.md`, fx-hlperf3 paragraph):
- The manager samples the commit charge every 250 ms. One growth targets the
  low-water mark + the largest commit rise of the last 4 s + the waiting commit,
  rounded up to 16 MiB extents. Beyond the waiters' own extents it adds at most
  `PAGER_GROW_MAX_EXTENTS` = 7.
- The new backend call `reserve(ctx, extents)` makes the file reach every extent
  with 1 MiB cache-accepted reservations and one durability barrier. The extents are
  then mapped one at a time (maps issue no flush), and waiters are woken after each.
- The fx-pagergrow rules hold: the disk reserve bounds the count, a refused
  reservation refuses the growth, a quiesce between two maps publishes nothing more,
  and the resumed store maps the reserved extents without allocating.

Why 7: with 4 KiB clusters an extent changes 64 FAT sectors in two FATs. Each phased
FAT sector holds 7 spare ordered copies, so one extent costs 256 KiB of the cache's
ordered limit (2 × dirty budget, ≤ 1 MiB). Seven extents fit that limit, so the
growth's own barrier drains them. A trace of 8 extents (stack trace in
`cache_reserve`) showed the cache draining once more mid-reservation.

`tests/host/fs/test_pagergrow.c` (`grow_many_case`, T23-shaped volume):

| Growth | Cache | Flushes | Write requests / sectors | T23 from counts | Every flush behind 200 ms of game I/O |
| --- | --- | --- | --- | --- | --- |
| 1 extent | 16 MiB | 3 | 37 / 100 | 73.0 ms | 652 ms |
| 7 one-extent growths | 16 MiB | 21 | 259 / 700 | 542.5 ms | 4725.7 ms |
| 7 extents, one growth | 16 MiB | 3 | 235 / 676 | 495.2 ms | 1092.8 ms |
| 8 extents, one growth (rejected size) | 16 MiB | 6 | 271 / 776 | 567.9 ms | 1763.1 ms |
| 7 extents, one growth | 2 MiB | 12 | 244 / 688 | 511.0 ms | 2901.4 ms |
| 7 extents in 4 reservations of ≤ 2 (review r1: the cap a 2 MiB cache's live budget gives) | 2 MiB | 21 | | | 4710.8 ms |

`tests/host/pager_test.c` (production pager, T23 cost model: 586 ms per barrier,
66 ms per extent):

| Case | Before (one extent per growth) | After |
| --- | --- | --- |
| `hl_load_growth`: 192 MiB load, 128 MiB beyond the mark | 9 growths, 4 commit waits (1882 ms in all, longest 1010 ms) | 2 growths (12 extents, ≤ 7 at once, 2 barriers), 1 wait of 626 ms |
| `big_waiter`: 200 MiB commit, no headroom | (one growth per extent) | 1 growth 1 → 14 extents, waited 2040 ms (its own extents' reservation); since review r1 two reservations (7 + 6), the same modelled time |
| `multi_extent_rules` | | quiesce: 1 of 4 published, resumed store at 5 extents (file 5); refusal; disk reserve |

## 2. Per-call page buffers (class audit)

Windows keeps these temporaries on the stack or in the process heap. Wine 10.0
`dlls/kernelbase/process.c` `GetEnvironmentVariableA` allocates a process-heap
buffer sized to the caller's (`HeapAlloc(GetProcessHeap(), 0, size * sizeof(WCHAR))`);
`dlls/kernel32/profile.c` `PROFILE_Load` reads the file into a process-heap buffer
of its size (`HeapAlloc(GetProcessHeap(), 0, dwFileSize)`). CiukiOS used `k32_alloc` (a `W32_VM_ALLOC` page mapping, a demand-zero
fault, then `W32_VM_FREE`) per call.

| Path | Before | After | Test |
| --- | --- | --- | --- |
| `GetEnvironmentVariableA` (environment.c) | 64 KiB mapping per call | 512-WCHAR stack buffer; a longer value gets one buffer of its size | `kernel32_identity_test.c`: 10 short reads 0 mappings (before 10); 700 chars 2 (before 2) |
| `GetEnvironmentVariableW` (unicode.c) | mapping per call | 512-byte stack buffer, retry sized to the value | `kernel32_unicode_test.c` |
| `*ProfileString*`, `*ProfileInt*`, `*ProfileStruct*`, writers (profile.c) | 64 KiB mapping per read, two per write | process heap, exact file size | `profile_test.c`: 15 reads + 2 writes of a 4 KiB WIN.INI: 0 mappings (before 22), 22 heap blocks |
| W→A string arguments (wide.c `text()`), `profile_string`, `OutputDebugStringW` | one mapping per string argument and result | 264/512-byte frame buffers; longer strings keep a mapping | `kernel32_upper_test.c`: 6 calls 0 mappings (before 19); a 280-character value 1 |

Audited and not changed (not on a game's per-frame path, or a decision needed):
- `condition.c` `SleepConditionVariableCS`: a page plus `CreateEvent`/`CloseHandle`
  per wait, reached through `sdk/gallium/platform/pe_pthread.c` `pthread_cond_wait`.
  The waiter record is off the stack on purpose (termination cleanup), and the D3D
  condition test asserts no records or events are left, so a per-thread cached waiter
  needs a design and a harness change.
- `collate.c` `CompareStringA/W`, `paths.c` `SearchPathA` (only on a miss),
  `ntdevice.c` `cdrom_ioctl`, `ExpandEnvironmentStringsW`, `CreateProcessW` strings.
- DirectDraw (not one of the DLLs the directive names): `d3dbridge.c`
  `bridge_work_pin` (one page per pinned object per draw), `blit.c` clipper
  (16 KiB), `surface.c` `dd_present` windowed (16 KiB), and four smaller sites.
- GDI32 `display_dpi` uses the GDI heap; only its environment read was a mapping
  (fixed above).

## 3. USER32 in level transitions

Window handles are looked up by a linear scan over the 512-slot table
(`u32_window`), and `u32_root` calls it once per ancestor. 813 of the 1439 USER32
samples were these two functions. Wine 10.0 `dlls/win32u/window.c` `get_user_handle_ptr`
indexes the handle table directly (`USER_HANDLE_TO_INDEX`, then a handle compare).
Changes:
- `runtime.c` `u32_window`: a 1024-entry hint table (handle hash → slot + 1),
  validated by comparing the handle; a miss scans only up to `u32_window_end`.
- `display.c` `u32_display_cache` and `placement_check`: loops bounded by
  `u32_window_end` instead of all 512 slots.
- `desktop.c` `surface_carry`: on a resize the new area is painted per pixel only in
  the (at most two) rows that hold both old and new pixels; the carried part is a
  `w32_copy` per row instead of `w32_put16` per pixel.

`user32_test.c` (production USER32, 29 windows, highest slot 30):

| Measure | Before | After |
| --- | --- | --- |
| Slots compared, lookup of the child in the highest slot | 31 | 1 |
| Slots compared, handle not in the process | 512 | 32 |
| Lookups per `u32_root` of the child | 5 | 1 |
| Slots probed per `u32_display_cache` | 1536 | 344 |
| `u32_display_cache` host time | 41.0 µs | 10.2 µs |
| `IsWindowVisible` host time | 27 ns | 15 ns |

The resize test checks 39600 pixels after three resizes (larger, taller and narrower,
smaller): each one holds the carried bits or the class background.

`primary_inputs_changed` (99 samples) is already bounded by `u32_window_end` and
memoises by generation; it was left unchanged.

## 4. Not changed

System-call exit work and `kernel_ms` accounting (directive item 4).

## Review r1 fixes (2026-12-20)

The review (`build/codex/evidence/hlperf3-review-r1.md`) found one Medium and three Low
items; the lead's directive section "Review r1 fixes" decided them.

1. **Medium: a reservation that fails part-way.** `pagefile.c extend_to` keeps the
   1 MiB steps the cache accepted and makes them durable (the barrier after a failed
   step). The pager neither mapped nor released them, so the file held up to seven
   unpublished extents until the next boot, and on a nearly full disk every later
   growth was refused: its admission counted those extents as new clusters. Now
   `grow_for` calls the backend's `shrink(published extents)` when a growth that
   reached the backend ends early in an active store: a failed reservation, or a
   failed map or publication after it (the same class). A quiesced store keeps the
   tail for the resumed store, as fx-pagergrow designed. More than one extent per
   growth is admitted only from an exact free count (`space_known`): while FAT
   still counts after mount its sample is an upper bound, and a growth adds one
   extent, as before fx-hlperf3. `[pager] grow` records carry `release=`.
2. **Low 2: a waiter's reservation had no size cap.** `grow_for` reserves at most
   `PAGER_GROW_MAX_EXTENTS` at once. A waiter's larger growth takes one barrier per
   chunk of 7, publishes each chunk's extents, and checks for a quiesce before the
   next chunk, so a shutdown waits for one chunk at most.
3. **Low 3: the conditions of the cap.** Kept as a constant; `pager.h` now states
   when 7 extents fit one barrier (dirty budget at its 1 MiB cap, i.e. a cache of
   8 MiB or more; 4 KiB clusters or larger; no other dirty, phased or reserved data)
   and what happens otherwise (more flushes, same order and durability). A cap
   derived from the live budget was measured and rejected: on a 2 MiB cache the
   same 7 extents in reservations of 2 took 21 flushes and 4710.8 ms behind game
   I/O, against 12 flushes and 2901.4 ms for one reservation of 7 (and 21 flushes
   for seven one-extent growths).
4. **Low 4: the window hint after destroy and slot reuse.** `user32_test.c` creates
   a child, looks it up (hint stored), destroys it, and checks the lookup misses
   (33 slots compared, `u32_window_end` 32); a new window takes the same slot
   (slot 31) and the old handle still misses while the new one is found in 1.

Host evidence:

| Test | Result | Against HEAD `8dfe7e153` `pager.c` |
| --- | --- | --- |
| `pager_test.c` `partial_reservation` (the review's scenario: free = reserve + 4 extents + 4 KiB, the reservation keeps 2 and fails; also with another writer filling the disk) | refusal; file trimmed to the published extent, free space as before (+ 2 extents after the other writer); the retry grows 4 (2 with the other writer) | FAIL: file 3 extents, released 0 |
| same, a map failure after the reservation | 2 of 4 published, the rest released, counted as a growth | |
| same, a refusal before any step | `shrink` called, no change | |
| `bound_sample_one_extent` | 1 extent per growth while FAT counts (no reservation), then 3 in one reservation | FAIL: several reserved while counting |
| `chunked_waiter` (20-extent waiter) | 1 growth, 3 reservations (≤ 7); quiesced in the first chunk: 1 reservation, 7 held, 0 published, resumed store maps them and reserves 2 more | FAIL: one reservation of 20 |
| `test_pagefile.c` `partial_reserve_release` (production FAT, 288 MiB image filled to 2 extents + 1.5 MiB) | reserve of 4 more: -ENOSPC, 33 MiB kept and durable; `shrink(1)`: file 16 MiB, free 34304 KiB again; a release with nothing held writes nothing; the next 2-extent growth fits; fsck clean | |
| `test_pagergrow.c` `grow_chunked_case` | 21 flushes in 4 reservations of ≤ 2 at 2 MiB (12 in one of 7) | |
| `user32_test.c` window hints | destroyed handle misses (33 ≤ end + 1), reused slot found in 1, old handle misses | |

## Host verification

Commands and exit codes are in `build/codex/hlperf3-report.md`. Passing: the filesystem
pagefile, fatchain, logonstall, pwst and diskmgmt groups (fsck clean); pager_test under
ASan/UBSan; commit admission and commitwait; the production USER32 fixture; hlmenu6 round 3 (old
runtime.c substituted); hlpaint3; hlreturn; hlmenu9; the kernel32, installer, app-gate and
named-pipe/mailslot/device suites.

Failures that do not come from this change:
- `test_protect_trace`: kernel32 DLL link, duplicate `_k32_ndisdev_handle`. The same error
  occurs with this change's kernel32 files at base.
- `test_kernel32.test_lock_wake_without_waiters`: the extracted span of `opengl32/context.c`
  uses `BOOL` before it is declared.
- `test_testerlogs.test_kernel_tasks_cover_the_sources`: NDIS task names missing from scrub.c.
- `win16 test_apps.test_data_transfers`: a use-after-free in `sdk/win16/ui/dde.c`. `retire()`
  frees a native DDE block, and a later `graphics16` passes it to GlobalSize. The base fixture
  fails 7 of 40 runs with ASLR on and every run under gdb; with this change it failed once and
  passed 41 times.

## Records to check on the next trial

- `[pager] grow ... added=` during the first Half-Life load: two or three growths,
  `added=` up to 7, and `[pager] commit-wait` records shorter and fewer than 295 and
  565 ms.
- `[pager] stats ... extents=total/last`.
- `[pager] grow ... release=`: 0 on every record (a non-zero value names a trim that
  failed; the tail then stays until the next boot).
- `[prof]` for hl.exe: `u32_root` and `u32_window` samples near zero.
- `[3d] vm` `small` during play, against 476 in boot 197.
