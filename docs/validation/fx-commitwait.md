# fx-commitwait report: every commit admission waits for the swap file to grow

Worktree `/home/peronslayer/Desktop/CiukiDEV/CiukiOS-wt-commitwait`, branch `wt/commitwait`, base 949537be1.
Implementer: Claude agent. Written 2026-12-09 (CET). No commit, no QEMU, no image build.
Nothing is published. All evidence logs are in `build/codex/cw/`.

## Windows 98 model (sources)

- Windows 98 Resource Kit, chapter 26 "Optimizing the Swap File" (`build/rskt/wrkc26_3.htm`): "The Windows 98
  swap file is dynamic, so it can shrink or grow based on the operations performed on the system and based on
  available disk space." It also says "make sure that the disk containing the swap file has ample free space so
  that the swap file size can shrink and grow as needed". A maximum equal to the current free space is not a
  fixed limit: Windows "assumes that it can increase the swap file beyond that size if more free disk space
  becomes available". Chapter 26 also covers performance tuning (wrkc26_1) and the System Monitor memory
  counters (wrkc26_9).
- Microsoft KB Q128327 (Windows 95/98 dynamic swap file),
  https://techshelps.github.io/MSDN/KB/Source/zMiscellaneous/Q128327.htm.
- Contract checked: the f0-49 pager in `docs/design/boot-memory.md` (backing store, 16 MiB extents, disk
  reserve max(16 MiB, 5 %), growth "before admission needs them") and `docs/directives/f0-42` (Windows 98/ME
  memory model). The pager already grew before headroom fell below one extent, and `pager_commit_wait` already
  existed. The defect was that most admission sites never called it, and that the manager learned of short
  headroom only at its 1 s deadline.

## The fix

1. **One rule** (`src/kernel/include/ciuki/commit.h`, new): `ledger_admit(owner, pages, may_wait)`.
   - It tries `ledger_commit`. If that refuses and the caller may sleep, it calls `pager_commit_wait(pages)` and
     retries after every growth. It stops when a wait grows nothing.
   - It then calls `pager_anticipate()`.
   - `ledger_admit_wait(pages)` is the bare wait, for a site that must drop a lock first.
   - Without a ledger (host fixtures), the old promise fallback is kept.
2. **Every task-context admission uses it.** After the change, nothing outside `core/ledger.c` and `commit.h`
   calls `ledger_commit`; `tests/host/test_commit_admission.py` pins this. The audit table below lists every
   site.
3. **Paged page-in under a section lock** (`sections.c paged_commit`):
   - The page-in first tries the non-sleeping form up to three times, discarding the section's own clean pages
     in between, as before.
   - It then releases `s->lock`, waits for growth, and takes the lock again.
   - It rechecks the page (another fault may have read it: nothing is committed then) and the medium (`-ENXIO`
     when the medium is detached).
   - A final refusal is `-ENOMEM`, which reaches the fault as STATUS_IN_PAGE_ERROR with
     STATUS_INSUFFICIENT_RESOURCES (`exception.c`, unchanged).
4. **Batched credits.**
   - `map_view` takes one admission for all writable copy-on-write credits, before any credit is published and
     with no lock held.
   - `view_protect_inner` (VirtualProtect) takes one admission for the missing credits. The caller's `active`
     count keeps the view mapped, and no lock is held.
   - A refusal leaves nothing to undo.
5. **Failure names.** `sections.c` counts final refusals and records the refusing task
   (`w32_commit_refusals`, `w32_commit_refused_since`).
   - The cached image path (`imagecache.c`) names the failed step: `address`, `map`,
     `relocation-base-collision` (only for a real `-EEXIST` at the preferred base), `copy` (the clone), `relocate`,
     or `commit` when this task's commitment was refused. `loader.c` logs `check=<step>`.
   - The uncached path logs `im->failure`, else `commit`, else `relocation-base-collision`.
   - A refused preferred-base mapping no longer tries a relocated copy, which would need more commitment.
6. **The trigger** (`core/pager.c`).
   - `pager_anticipate()` wakes the manager at once (`kwait_wake_irq`, any context) when the headroom left by an
     admission is below one extent (4096 pages) and a growth can run now. It counts `anticipations`.
   - The manager worker's predicate `pager_manager_ready` holds under the same condition. That is exactly
     `pager_manager_step`'s growth condition, so the predicate never holds over a step that cannot progress: a
     blocked growth (disk full) is not anticipated for its 30 s retry delay.
   - Before this change, the manager learned of short headroom only at its 1000 ms deadline. Fact 4 of the
     directive shows the growth arriving after the crash.
7. **The notice** (`core/devices.c` producer):
   - `commit_available_pages = ledger_commit_headroom() + pager_growable_pages()`. The consumer
     `lr_memory_sample` (`apps/desktop/low_resources.h`) is unchanged.
   - `pager_growable_pages` applies `grow_one`'s rule (free ≥ reserve + rounded extent size) extent by extent, up
     to the extent maximum or the manual maximum. It uses a disk sample at most 10 s old, taken in manager
     context; a growth lowers the cached free space.
   - It returns 0 while growth is blocked, the store is not active, or the disk was never sampled. It reads no
     disk and takes no lock, so call 76 can use it in any context.
   - `abi.h`: comment only (the meaning of `commit_available_pages`), no layout change.
8. **Trial visibility.** The `[pager] stats` record gains `commit=waits/growths/anticipations`, and
   `record_same` compares them. Its consumers match only the record's prefix (`bootlog_statistics_test.c`).
9. Docs: `docs/design/boot-memory.md` (the Commit paragraph and the growth row),
   `docs/design/low-resource-warnings.md` (growable swap counted; the outdated "preallocated pagefile" sentence
   corrected) and `docs/developer-api.md` (regenerated).

## Audit table

Before the fix, these were the direct `ledger_commit` callers in the parent tree (from
`grep -rn 'ledger_commit *('`, excluding `ledger.c`):
`kmod_platform.c:45`, `lwip/stack.c:628`, `uaddr.c:710/715`, `sections.c:203/470/634/1117`,
`dosvm_pool.c:563/564`. `ledger.c` has no internal caller of `ledger_commit`; it only defines it.

### Refusable commit admissions

| Site (fixed tree) | Context and locks | Before | Outcome |
| --- | --- | --- | --- |
| `proc/uaddr.c:711` `commit_admit`: VirtualAlloc/mmap MEM_COMMIT, user ranges | syscall task context, no object/pager level (as before) | waited (one loop) | `ledger_admit(MM_USER_PRIVATE, pages, true)`: same rule plus the anticipation wake. Tests: 32 MB VirtualAlloc (Win32 harness, pager_test) |
| `proc/win32/sections.c:225` `section_initialize_mode`: CreateFileMapping (pagefile/file sections), image sections, relocated clones (`w32_image_section_clone`) | syscall/loader task; image build flag (`w32_image_build_enter`, a flag, not a lock) held during cache builds; no kmutex | refused at once (old line 203) | `section_admit` waits for growth. **This was the trial's vgui2 failure.** Tests: 840-page clone, 64-page CreateFileMapping |
| `sections.c:500` `map_view` COW credits: MapViewOfFile FILE_MAP_COPY, image views (writable pages) | view not yet registered, no lock | per-page refusal, no wait (old 470) | one admission for all credits, waits. Test: 64-page COPY view; the vgui2 image view (838 writable pages) |
| `sections.c:675` `view_protect_inner`: VirtualProtect to a writable protection on a COW view | `active` held by `w32_view_protect`, no lock | per-page refusal, no wait (old 634) | one admission for the missing credits, waits. Test: header page of the vgui2 view |
| `sections.c:1157` `paged_commit` (from `paged_page_in`): demand-paged image fault (`w32_view_access`, from `w32_fault`/`resolve_page`), `w32_image_section_read`, relocation of a paged copy (`reloc_get/put`) | `s->lock` (kmutex) held; `resolve_page` refuses under `preempt_holds` | non-sleeping commit plus discards, then refused (old 1117) | as before, then the lock is dropped across `ledger_admit_wait(1)`, then rechecks. Tests: section read, view fault, refusal |
| `vm/dosvm_pool.c:566`: paged DOS VM pool at `dosvm_create` | task context, no lock | one wait, one retry | `ledger_admit` (retries after each growth). The locked pool (line 562) is an eager RAM promise, unchanged. Test: existing `test_pool_commitment` (dosvm_test) |
| `net/lwip/stack.c:632` `net_stack_init` (1024 pages MM_NET) | `net_init` (boot or hotplug), `com_native.c` PPP start (syscall, no lock) | refused at once | `ledger_admit(MM_NET, 1024, true)`. Before the desktop's first frame `pager_commit_wait` returns false at once (`boot_ready`), so boot is unchanged. Tests: static audit and kernel compile only (see Remaining) |
| `core/kmod_platform.c:49` `kmod_plat_commit` (from `kmod.c:624` module load) | `kmod_lock` (kmutex). It has no pager order level and is never taken by the manager's VFS/storage path | refused at once | `ledger_admit(MM_MODULE, pages, true)`. Boot-time loads behave as before (no `boot_ready`). Tests: static audit and kernel compile; `host_kmod_tests.sh` (table below) |

### Unconditional charges (`ledger_promise` with positive commitment): no refusal exists

| Site | What | Outcome |
| --- | --- | --- |
| `probes/probes.c:105`, `proc/surface.c:235/248`, `proc/win32/objects.c:55`, `proc/uaddr.c:744` | charged after the frame is already allocated (RAM-backed; failure is `pmm_alloc` → reclaim) | unchanged: not a commit admission |
| `proc/uaddr.c:968` | reservation only (committed 0) | unchanged |
| `vm/dosvm.c:3122` | VM admission charge after `dosvm_admit`, whose rule is RAM-based (DOSVM_HEADROOM) | unchanged; listed under decisions |
| `vm/dosvm_pool.c:562` | locked (eager, pinned) pool | unchanged (RAM) |
| negative promises everywhere | releases | unchanged |

### Paths that reported a commit refusal as something else

| Path | Before | After |
| --- | --- | --- |
| `loader.c:175` cached `W32_LDR_IMAGE` | always `check=relocation-base-collision` | `check=<step>`: `commit`, `copy`, `map`, `relocate`, `address`, `relocation-base-collision` (a real collision only) |
| `loader.c:209` uncached | `im->failure` or `relocation-base-collision` | `im->failure`, else `commit` when this task's commitment was refused, else the old name |
| status to the SDK loader | `w32_status(-ENOMEM)` = 0xC0000017 | unchanged. The user loader still turns any refusal into 193 (see decisions) |
| view fault | `-ENOMEM` → STATUS_IN_PAGE_ERROR / 0xC000009A | unchanged, and now only after the store cannot grow |
| CreateFileMapping / MapViewOfFile | error 8 | unchanged (error 8), now only after the store cannot grow |

## Host evidence: parent (949537be1) vs fix

Parent tree: `git archive HEAD src tests/host apps sdk` into `build/codex/commitwait-parent`, with the new
test files copied in unchanged. In the parent's scratch copy only, `test_commitwait` reads `CW_ONLY`, plus one
probe that prints each later site alone. That copy is never part of the worktree.

| Test | Parent | Fix |
| --- | --- | --- |
| Win32 harness `--commitwait`, vgui2-shaped DLL (840 pages, 0x600 raw bytes, preferred base taken), 64 pages of headroom, growable pagefile | exit 1: `status=0xc0000017 check=relocation-base-collision waits=0 growths=0` (the trial's fact, reproduced) | exit 0: loads relocated at 0x410000 after 1 growth (4096 pages); no wait under a lock |
| same, store cannot grow | (not reached) | refused, `check=commit`, nothing left committed |
| CreateFileMapping 64 pages, 8 pages of headroom | exit 1 at the section call | exit 0, 1 growth |
| MapViewOfFile FILE_MAP_COPY 64 pages (probe alone) | `status=0 error=8 waits=0 growths=0` | admitted after 1 growth |
| VirtualProtect credit, 0 pages of headroom (probe alone) | `status=0xc0000017 waits=0 growths=0` | admitted after 1 growth |
| VirtualAlloc 32 MB, 64 pages of headroom | (passes on the parent too: uaddr already waited) | admitted, 2 extents grown |
| paged section read, 0 pages of headroom | exit 1 at `w32_image_section_read` | read after 1 growth, lock released (`commit_wait_locked=0`) |
| paged view fault (probe alone) | `err=-12 waits=0 growths=0` | faulted in after 1 growth, lock released; store cannot grow: `-ENOMEM`, nothing committed |
| `devices_test`: `commit_available_pages` with 6000 growable pages; `lr_memory_sample` with 100 pages of headroom | exit 134: assertion at line 351 (the producer ignores growable swap) | exit 0; the notice is raised only when the pagefile cannot grow |
| `pager_test` anticipation: headroom 100 after an admission | exit 1: `FAIL ledger:845 pager_manager_ready(g_ticks)` | exit 0: immediate wake, 840 pages admitted without a wait, 32 MB grows 2 extents, blocked growth not anticipated |
| `pager_test` growable pages (300 MiB free: reserve-bound; 2048 MiB: extent-limit-bound) | (not reached; symbol absent) | exit 0: promised = published, 16384 and 258048 pages |
| `test_commit_admission.py` (static audit) | FAILED (failures=4, errors=2) | OK (6 tests) |

## What to read on the next trial boot

- Starting the Half-Life game (WON 1.1.1.0): `[win32] load pid=N check=…` must **not** appear for `vgui2.dll`,
  and `demand … dll=vgui2.dll ok=1`. No `crash … module=GameUI.dll+0000aaab`.
- `[pager] grow extents=N capacity=… free_mib=…` should appear **while** the game loads, before or at the large
  DLL loads, not after a crash. The fact-4 situation (`swap_capacity=4096` with ~96 K pages committed)
  produces one or two growths at that moment.
- The `[pager] stats` record ends with `commit=W/G/A`: commit waits, waits that grew the store, and immediate
  manager wakes. After the game starts, A > 0, and G ≥ 1 if the store had to grow during an admission. If A > 0
  and W = 0, the anticipation grew the store before any admission had to wait.
- If a load still fails, the name says why. `check=commit` means the store could not grow; a preceding
  `[pager] grow extents=N result=-28 free_mib=… reserve_mib=…` says whether disk free space was below
  max(16 MiB, 5 %) + 16 MiB. `copy`, `map` and `relocate` are the other steps. `relocation-base-collision` now
  means only a real base collision.
- The "Out of memory" notice should not appear while `free_mib` exceeds the reserve by more than one extent.

## Decisions needed (lead / owner)

1. **Error code to the application.** The SDK user loader's image callback (`sdk/win32/services/ciuki.c`)
   returns NULL for any kernel status, and LoadLibrary then reports 193 (ERROR_BAD_EXE_FORMAT). For a refused
   commitment, Windows reports ERROR_NOT_ENOUGH_MEMORY (8). Passing the status needs a change of the SDK
   services interface, which this directive did not cover. The kernel log keeps `error=193` because that is
   what the application sees.
2. **Waiting under `kmod_lock`.** A module load beyond RAM now waits ≤ 10 s for the pagefile with
   `kmod_lock` held. Other module loads queue behind it. The pager's manager and storage path never take
   `kmod_lock`. Alternative: pre-admit before taking the lock.
3. **Waiting under the image build flag.** A cache build (clone, view credits) may wait ≤ 10 s with
   `w32_image_build_enter` held, and other image loads queue behind it. This is the Windows 98 behaviour (the
   allocation waits for the swap file), but it serializes loads while the store grows.
4. **`dosvm_admit`'s RAM rule** for VM creation (`dosvm.c`) is unchanged by contract. A DOS VM start is still
   refused by RAM headroom even when the pagefile could grow; only its pool commitment waits.
5. **Anticipation threshold:** one extent (4096 pages, 16 MiB), the manager's existing growth condition. Not
   tuned.

## What remains

- `lwip/stack.c` and `kmod_platform.c` are covered by the static audit and the kernel-flag compile, not by a
  short-headroom behavioural host test. No host harness links `net_stack_init` (LWIP_HOST compiles it out), and
  `kmod_unload_test.c` stubs `kmod_plat_commit`.
- Failure naming is per task. If another task is refused between a load's start and its failure, the load's
  name falls back to `copy`/`map` (log text only).
- QEMU and trial evidence: the lead's.

## Verification (exact commands, exit codes)

All runs used `nice -n 19` with `timeout` (≤ 900 s), one at a time, and `ASAN_OPTIONS=detect_leaks=0` where
ASan is used. Logs are in `build/codex/cw/`. Scratch scripts live in the session scratchpad
(`buildcore.sh` = the `test_kernel_core.py` clang command; `kcheck.py` = `scripts/build_kernel.py` CFLAGS,
frame flags and lwIP includes; `dosvm.sh` = the `dosvm-setup` and `dosvm-default` groups of
`host_kernel_tests.sh`).

| Command | Exit |
| --- | --- |
| `kcheck.py` on devices.c, kmod_platform.c, pager.c, lwip/stack.c, uaddr.c, imagecache.c, loader.c, sections.c, dosvm_pool.c (build_kernel.py flags, 4 KiB frame limit) | 0 (each file 0) |
| `buildcore.sh` (fix) then `core --commitwait` | 0, 0 |
| `core` (fix, full default sequence) | 0 (`w32 core: checks=732951 PASS`) |
| `buildcore.sh` (parent) then `CW_ONLY=image/sections/paged core --commitwait` | 0, then 1/1/1 |
| parent `CW_ONLY=singles core --commitwait` (probe) | 0 (prints three refusals, waits=0) |
| `clang … tests/host/devices_test.c …` then `devices_test` (fix / parent) | 0 / 134 |
| `clang … tests/host/pager_test.c` then `pager_test` (fix / parent) | 0 / 1 |
| `python3 -B -m unittest discover -s tests/host -p test_commit_admission.py` (fix / parent) | 0 / 1 |
| `ledger_test` normal and strict (host_kernel_tests.sh commands) | 0, 0 |
| `dosvm.sh` (dosvm_test default; run from the worktree root) | 0 (`dosvm host tests: PASS (206029570 checks)`) |
| `python3 -B -m unittest tests.host.win32.test_kernel_core` | 0 (13 tests OK) |
| `python3 -B -m unittest tests.host.win32.diagnostics.test_diagnostics` | 0 (3 tests OK) |
| `python3 -B -m unittest tests.host.win32.test_kernel_loader` (worktree without `build/external/wine-10.0`) | 1: 13 OK, 10 errors, all `FileNotFoundError …/build/external/wine-10.0/include/objbase.h` (missing input, not this change) |
| the same 10 tests, with `build/external/wine-10.0` temporarily linked to the main checkout's staged copy (read-only; `wine_upper.py` never writes it; link removed afterwards) | 0 (10 tests OK, 720 s) |
| `python3 -B -m unittest tests.host.win32.user32.test_user32` | 0 (6 tests OK) |
| `python3 -B -m unittest tests.host.win32.dialogs.test_dialogs` | 0 (41 tests OK) |
| `python3 -B -m unittest tests.host.win32.input.test_input` | 0 (7 tests OK) |
| `bash scripts/test/host_kernel_tests.sh --abi` (the ABI section: abi_layout, devctl, desk opcodes) | 0 (`abi layout: PASS (5467 …)`); `abi.h` changed by comment only, so `abi_layout_test.c` has no new rows. No syscall or message numbers are used |
| `python3 scripts/gen_api_reference.py` | 0; `docs/developer-api.md` gains the two-line `abi.h` comment |
| `python3 -B tests/host/test_klog_formats.py` (the new `[pager] stats … commit=%llu/%llu/%llu`) | 0 (3 tests OK) |
| `pager_test` again after the stats-record change | 0 |
| `python3 -B tests/host/test_worker_loops.py` (manager predicate) | 0 |
| `bash scripts/test/host_kmod_tests.sh` | 124: killed at the 15 min cap inside the Radeon R100 full-size 3D precision group. Before that, the groups kmod-loader-fixture/elf/lifecycle/read and kmod-loader-kernel-compile (`kmod_platform.c` exit 0) passed, plus shared-services; 0 FAIL lines. The remaining 3D groups do not use `kmod_platform.c` |
| `python3 -B -m unittest discover -s tests/host -p test_commit_admission.py` (final tree) | 0 |

No app or SDK C file was touched, so no `ciuki-cc` compile was needed (`apps/desktop/low_resources.h` is only
included by `devices_test.c`). Deskui, the compositor and `apps/libdeskui` were not touched.

## Files

- New: `src/kernel/include/ciuki/commit.h`, `tests/host/win32/kernel_commitwait_test.inc`,
  `tests/host/test_commit_admission.py`.
- Kernel: `core/pager.c`, `core/devices.c`, `core/kmod_platform.c`, `include/ciuki/pager.h`,
  `include/ciuki/abi.h` (comment), `include/ciuki/w32_objects.h`, `net/lwip/stack.c`, `proc/uaddr.c`,
  `proc/win32/{sections.c,imagecache.c,loader.c,image_section.h}`, `vm/dosvm_pool.c`.
- Tests: `tests/host/{devices_test.c,pager_test.c}`,
  `tests/host/win32/{kernel_core_test.c,test_kernel_core.py}`, `scripts/test/host_kernel_tests.sh` (runs the
  static audit after `pager_test`).
- Docs: `docs/design/boot-memory.md`, `docs/design/low-resource-warnings.md`, `docs/developer-api.md`
  (generated).
- Evidence logs: `build/codex/cw/*.log`; the parent-only probe copy is
  `build/codex/cw/parent-probe-kernel_commitwait_test.inc`. The parent tree and the binaries were deleted.
  Test runs left their usual outputs under the worktree's `build/host`, `build/tools` and `build/external`
  (lwIP, Mesa).
