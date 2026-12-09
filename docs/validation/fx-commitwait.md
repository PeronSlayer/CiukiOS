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

## Review

The independent review of round 1 (7757eb9f0), as written to
`build/codex/commitwaitrev-review.md`. Its findings are fixed in round 2 (next section).

Reviewer: Claude (independent session), 2026-12-09. Tree: `wt/commitwait`, base 949537be1, uncommitted diff plus
`src/kernel/include/ciuki/commit.h`, `tests/host/test_commit_admission.py` and
`tests/host/win32/kernel_commitwait_test.inc`. No tracked file was edited. No QEMU, no image build, no git
add/commit, nothing published. Scratch is under `build/codex/commitwaitrev/` (logs only; the parent tree and the
binaries were deleted after the runs).

### Summary

The core fix is right and does what the directive asks:
- One admission rule (`ledger_admit`).
- The four section sites now wait for the pagefile to grow.
- The paged page-in releases its section lock across the wait and rechecks the page and the medium afterwards.
- The manager is woken as soon as an admission leaves less than one extent of headroom.
- Call 76 counts the growable pagefile.

I found no deadlock with the pager manager's growth path. Accounting is exact on every path I traced.

One site still sleeps with a lock held: `kmod_lock`. The directive itself names the remedy (pre-admit before
taking the lock). Some smaller issues remain: failure naming, a check-then-create race widened by the new wait,
and test gaps.

**Verdict: SHIP WITH FIXES** (F1 and F2 before merge, or an explicit lead decision on F1; F3 to F9 may follow).

### Findings, ranked by severity

#### F1 (Medium) Module load sleeps up to 10 s per wait holding `kmod_lock`

- Where: `src/kernel/core/kmod_platform.c:49` (`kmod_plat_commit` → `ledger_admit(MM_MODULE, pages, true)`).
- Chain: `kmod_bind` (`src/kernel/core/kmod.c:574` `kmod_plat_lock()`) → step 3, `kmod.c:624`
  `kmod_plat_commit` → `ledger_admit` → `pager_commit_wait` (`task_sleep_ms(10)` loop, ≤ `PAGER_COMMIT_WAIT_MS`).
  The `ledger_admit` loop repeats after every growth.
- Why it matters:
  - The directive's rule for a site that cannot sleep is to release its locks and retry, or to pre-admit before
    taking the lock.
  - `kmod_lock` is a `KMUTEX_LEVEL_OUTER` kmutex. These functions block behind it for the whole wait:
    `kmod_binding_commit` / `_activated` / `_reject` (`kmod.c` ~784–819), `kmod_unbind` / `kmod_unload` /
    `unbind_class` (~921–990) and the kmod worker.
  - The display accel load (`drivers/fbdev.c:799` `accel_stub_load`; also `diagnostic_stub_load` at 2050) runs
    `kmod_bind` with a display attempt marker open. A pagefile wait there delays the accelerated display path,
    and every other bind/unbind queues behind it.
- Deadlock check, none found:
  - The manager's growth path is `pager_manager_step` → `grow_one` → `pf_grow`
    (`fs/pagefile.c:115`) → `vfs_pagefile_extend` / `vfs_pagefile_map` → FAT → block cache → built-in storage
    drivers. It never takes `kmod_lock`.
  - Module classes are display, audio, net and addin; there is no storage module.
  - `kmod_plat_read` already does VFS I/O under `kmod_lock`, so the order kmod_lock → VFS is established.
  - So this is a bounded stall, not a deadlock. It is still a sleep under a lock the directive asked to avoid.
- Suggested fix (pre-admit):
  - The pages (`rec->file_size`, `rec->ro_pages`, `rec->rw_pages`) come from the static manifest (`mrec(m)`), so
    they are known before line 574.
  - In `kmod_bind`, admit `file_pages + ro_pages + rw_pages` with `ledger_admit(..., true)` before
    `kmod_plat_lock()`.
  - Pass a `precommitted` count into the locked section; step 3 then takes it instead of admitting.
  - Release it (`kmod_plat_uncommit`) on every locked path that does not load: already loaded, defunct, refused,
    or another loader won.
  - Alternative: `ledger_admit(..., false)` under the lock; on refusal, unlock, `ledger_admit_wait`, relock, and
    re-run the `mod->state` checks.

#### F2 (Low–Medium) `w32_shared_map`: the new wait opens a duplicate KUSER_SHARED section

- Where: `src/kernel/proc/win32/sections.c:1456–1470` (`w32_shared_map`), with the wait in
  `section_initialize_mode` at `sections.c:225`.
- Scenario:
  1. Win32 process A starts while commit headroom is below one page. `w32_object_new` links `o` into
     `w32_objects` with `u.section == NULL`.
  2. `section_initialize(o, 4, PAGE_SIZE, …)` now sleeps in `pager_commit_wait`. Before this change it refused
     at once.
  3. Process B starts meanwhile. Its scan skips `o` (`it->u.section` is NULL), so it creates and initializes a
     second kind-4 section.
  4. Both set `w32_shared_frame = page` (`sections.c:1483`). The last writer wins.
  5. The other process keeps a KUSER_SHARED_DATA page that the tick updater no longer writes: a frozen
     TickCount / InterruptTime. Games that poll it would hang.
- This needs short commit, a growable store and two concurrent Win32 starts, so it is rare. The change created
  the window.
- Fix (either):
  - After `section_initialize` returns, re-scan `w32_objects` for a kind-4 section other than `o`. If one exists,
    release `o` and use that one.
  - Or serialize creation with a static flag plus kwait, as `w32_image_build_enter` does.

#### F3 (Low) A view fault now holds `v->active` across a ≤ 10 s sleep, which other view operations treat as busy

- Where: `sections.c:351–386` (`w32_view_access`: `v->active++` then `kmutex_lock(&s->lock)`) →
  `section_page_get` → `paged_page_in` → `paged_commit` (`sections.c:1157`), which drops `s->lock` but keeps
  `v->active`.
- While the faulting thread waits for growth:
  - `w32_view_protect` returns `W32_STATUS_DEVICE_BUSY` (`sections.c:729`, `if (v->busy || v->active)`), so
    VirtualProtect fails with ERROR_BUSY.
  - `unmap_view` returns `-EBUSY` (`sections.c:588`).
  - `w32_views_cleanup` logs `pinned view teardown` and stops (`sections.c:627–630`).
  - `pager_commit_wait` does not check process kill or `u->closing`, so an exiting process waits out the 10 s.
- Before the change this window lasted one disk read; the fault then failed. Plausible trigger: a loader thread
  patches an IAT with VirtualProtect while another thread demand-faults the same DLL view under short commit.
  Windows waits in that case; it does not fail.
- Fix:
  - Make `w32_view_protect` and `unmap_view` wait (kwait) for `active == 0` when `!v->busy`, instead of failing.
  - Let `pager_commit_wait` end early when the current process is exiting.
  - At least record this as a known deviation.

#### F4 (Low) `relocation-base-collision` is still printed for errors other than `-EEXIST` (question 5)

- Where:
  - `src/kernel/proc/win32/imagecache.c:1031–1039`. In `w32_image_cache_image`, the two early `return -EINVAL`
    (no `p->w32`; no pending slot for `source`/`bytes`) return before `*failure` is assigned.
  - `src/kernel/proc/win32/loader.c:175` then prints its default `failure ? failure : "relocation-base-collision"`.
- Inside the main body the answer to question 5 is yes:
  - `step` is `"relocation-base-collision"` only for `-EEXIST` at the preferred base.
  - Every failure path of `map_relocated` overwrites `*failure` (`copy`, `map`, `relocate`, `commit`).
  - A non-relocatable image at a taken base is correctly named a collision.
- Also, `loader.c:210` (uncached path) still uses `relocation-base-collision` as the catch-all for any
  `w32_loader_image` error without `im->failure`. That is not a commit refusal, but it is the same misleading
  name. Examples: `-ENOMEM` from `w32_process_init`, a hash read error in `image_section_map_inner`, address-space
  exhaustion.
- Fix:
  - Set `*failure = "image"` (or `"source"`) before the early returns.
  - Change both loader fallbacks to a neutral name (`"image"`), so that `relocation-base-collision` comes only
    from a real `-EEXIST`.

#### F5 (Low) `map_view` admits the view's credits before it checks the address

- Where: `sections.c:487–503` (credit admission, may wait and grow) runs before the reservation at
  `sections.c:510–531` (`w32_vm_alloc` / `ua_map_at`, which returns `-EEXIST` at a taken base). This order was
  already there; the wait is new.
- Effects:
  - A preferred-base attempt on a taken base can wait for growth, and grow the pagefile (under the image build
    flag), for credits it releases immediately.
  - `map_relocated`'s variant loop (`imagecache.c:957–970`) repeats this for each variant base.
  - In the vgui2 case the growth is needed anyway for the relocated view, so the cost is only latency.
  - Wrong name: a **non-relocatable** DLL (relocations stripped, or `W32_LDR_EXACT`) whose base is taken, with a
    store that cannot grow, is reported `check=commit`. The permanent cause is the collision.
- Fix: reserve the range first and admit the credits afterwards, or probe the range before the admission. In
  `w32_image_cache_image`, name the collision when the image cannot be relocated.

#### F6 (Low) `pager_growable_pages` can overstate the space while the FAT volume's free-cluster count is still running

- Where: `src/kernel/core/pager.c:504–515` (`space_sample`) → `fs/pagefile.c:175` `pf_space` →
  `fs/vfs.c:5076`. For FAT that is `fat_free_estimate(v, 0)`, which is an upper bound while counting; see the
  comment at `vfs.c:5079–5081` and `vfs_free_space_known`.
- Effect: early after boot, call 76's `commit_available_pages` can count pagefile extents that the disk cannot
  hold. The low-memory notice then stays off until the first refused growth sets `grow_blocked`. Everything else
  is conservative:
  - It returns 0 when growth is blocked, the store is not active or sticky, the disk was never sampled, or the
    store is at its extent maximum.
  - Units are right (bytes / `PAGER_PAGE` into pages, added to the `int64_t` headroom).
  - It reads no disk, takes no lock, and is safe under the `irq_save` in `devices_query` (`system_performance()`
    is a plain read).
- Fix: in `space_sample`, treat an unknown or still-counting free count as "not known" (`space_known = false`),
  for example through a backend flag from `vfs_free_space_known`. Or keep the last exact sample.

#### F7 (Low, tests) What the new tests do not cover

- The harness's modelled `pager_commit_wait` (`tests/host/win32/kernel_core_test.c:117–129`) returns without
  yielding. So `paged_commit`'s two recheck branches after the lock is taken again are never run:
  - another fault read the page (`return 1`, `sections.c:1169–1172`);
  - the medium was detached (`-ENXIO`, `sections.c:1173–1174`).
  The retry when the admission after the relock fails although growth happened is not run either. These are the
  new concurrency-sensitive paths.
  - Suggestion: a hook in the model wait that does one of two things. It can populate `s->pages[index]` through a
    second `w32_image_section_read` of the same page, or detach the backing (`big_images` helpers). Then assert
    that nothing is committed and the result is right.
- The harness comment says "production pager_commit_wait never runs under one [kmutex]". That is false today:
  `kmod_lock`, see F1. The model's stricter "no kmutex" rule is fine for the Win32 sites, but the comment
  overstates production.
- `lwip/stack.c` and `kmod_platform.c` have no short-headroom behavioural test; the report says so.
- `pager_test` does not cover `pager_growable_pages() == 0` before any disk sample.
- `commit_anticipation` admits the 840 pages with `ledger_commit` directly, so `ledger_admit`'s call to
  `pager_anticipate` is pinned only by the static regex in `test_commit_admission.py`.

#### F8 (Nit) `ledger_admit` cannot end if `ledger_commit` refuses for a reason other than headroom

- Where: `src/kernel/include/ciuki/commit.h:41–42` together with `pager.c:694–695`. `pager_commit_wait` returns
  `true` without sleeping when `headroom >= pages`.
- `ledger_commit` also refuses an invalid owner (`owner >= MM_OWNERS`). Every caller passes a constant, so this
  cannot happen today, but the shared helper would then loop forever.
- In `paged_commit`, `grew` is also true when nothing grew (the headroom was already enough). That is harmless:
  the next non-sleeping admission succeeds or makes progress.
- Fix: `if ((unsigned)owner >= MM_OWNERS) return false;` in `ledger_admit`, or a bounded retry count.

#### F9 (Info) The manager now takes the pagefile drive's VFS lock every 10 s

- Where: `pager.c:612–617` (`space_sample` in `pager_manager_step`) → `vfs_free_space` → `vfs_lock`.
- On FAT this is a cached estimate with no disk I/O. It adds no deadlock: no `ledger_admit` runs under a VFS lock,
  and kmod's commit is taken before `kmod_plat_read`.
- While a long VFS operation holds the drive lock, the manager blocks. It would block there anyway as soon as it
  needed to grow. Recorded for completeness; no change required.

### Answers to the six questions

#### 1. Sleep legality, call chain per site

| Site | Context at the wait | Verdict |
| --- | --- | --- |
| `uaddr.c:711` `commit_admit` | unchanged (syscall task, ASPACE at most) | OK |
| `sections.c:225` `section_initialize_mode`: CreateFileMapping (`w32_section_call` :853), image create (:961, under the image build flag), clone (:1711, under the build flag from `imagecache.c:1044`), shared/status pages (:1470, :1516) | no kmutex, no order level above ASPACE, no `preempt_holds` | OK. F2 is a race, not a lock |
| `sections.c:500` `map_view` credits | view not registered, no lock; callers are `w32_view_call`, `image_section_map_inner`, `w32_image_view_map` (the last under the build flag) | OK; F5 |
| `sections.c:675` `view_protect_inner` | only `v->active` (from `w32_view_protect`); callers are syscall, `loader.c:324`, `imagecache.c:481`, `sections.c:1602/1642` | OK |
| `sections.c:1157` `paged_commit` | `s->lock` is released across `ledger_admit_wait(1)` | OK, see below |
| `dosvm_pool.c:566` | unchanged context | OK |
| `lwip/stack.c:632` | boot: `boot_ready` is false, so the wait returns at once. Later: PPP start syscall (`com_native.c:133`, a user pin only) or `netbios_start` (task) | OK |
| `kmod_platform.c:49` | **`kmod_lock` held** | F1 |

- **`paged_commit` in detail.** Its callers hold only that `s->lock`:
  - `w32_view_access` (also `v->active`);
  - `w32_image_section_read`;
  - `w32_image_section_relocate` (also the build flag).
  So taking the lock again cannot invert the lock order.
- **What the recheck covers.**
  - The page published meanwhile: nothing is committed.
  - The medium detached: `-ENXIO`, which feeds the existing media prompt in `exception.c:118`.
  - During the drop, `w32_image_paged_trim` (reclaim) may discard clean pages of the section. Relocation-written
    pages are `PAGED_DIRTY` and never discarded.
  - A discarded clean page is read again from the file with the same bytes, so a relocation that drops the lock
    halfway stays consistent.
  - A relocation that fails halfway unmaps the copy (`imagecache.c:993`).
- **The image build flag.** It is a flag; its only waiters are image loads and exec opens (`cache_entry`,
  `exec_open`, `exec_map`, `exec_retain`). The reclaim worker's `w32_image_cache_trim` skips the cache part when
  the flag is busy (`imagecache.c:1165`). It then takes only section locks, and no waiting admission holds one.
  Process exit does not wait for the flag. No deadlock. Holding the flag only serializes loads for up to 10 s
  (report decision 3).
- **`preempt_holds` and order levels.** `pager_commit_wait` refuses under `preempt_holds` and under any order
  level at or above MANAGER. `resolve_page` already returns `-EBUSY` for a section fault under `preempt_holds`
  (`uaddr.c:1281`).

#### 2. Accounting

Exact on every path traced:
- `section_initialize_mode`: admitted equals `s->committed`. The early failure frees `s` before
  `s->committed` is set; the free path releases it (`sections.c:182`). No double release.
- `map_view`: the counting loop and the publishing loop use the same `s->protection` condition. Protection
  writes happen only before publication (`sections.c:1002`, `:1725`). So admitted equals the number of
  `COW_PROMISE` credits, and `view_free` releases one per credit on every later error. `w32_alloc` zeroes
  (`kzalloc`).
- `view_protect_inner`: credits cannot change between the two loops. A fault only turns a nonzero credit into
  `UINT32_MAX`, and a concurrent protect gets DEVICE_BUSY. Admitted equals the number of `fresh` entries. A
  `ua_w32_change` error releases exactly those.
- The clone in `map_relocated`: a failure inside the clone releases through `w32_release` → `s->committed`. A
  map or relocate failure releases the copy.
- `paged_commit` retries: each successful non-sleeping admission charges exactly one page. Return 1, `-ENXIO`
  and `-ENOMEM` charge nothing. `paged_page_in` releases the one page on a later allocation or read error.
- The host runs agree: "nothing left committed" in each refusal case.

#### 3. Anticipation and the worker predicate

- **No busy loop.** `pager_manager_ready` holds only when `growth_possible(now) && headroom < PAGER_EXTENT_SLOTS`.
  That is exactly `pager_manager_step`'s growth branch. Each such step either:
  - grows (progress; `pf_grow` flushes, so it sleeps on I/O), or
  - sets `grow_blocked` for `GROW_RETRY_MS`, which makes the predicate false.
- **The degenerate cases are bounded:**
  - an extent published with zero usable slots;
  - headroom that stays negative because free RAM fell.
  Both are bounded by `pager_max_extents()`. The same growth already happened at one extent per second before
  the change.
- **The disk-full case:** one attempt per 30 s, as before.
- **The wake is legal.** `kwait_wake_irq` is legal from any context, and `pager.manager` is the same kind of
  static queue as `pager.work`, which `pager_wake` already wakes this way. All `pager_anticipate` callers are in
  task context.
- **Host checks.** `test_worker_loops.py` passes. `pager_test` shows a blocked growth is not anticipated.

#### 4. `commit_available_pages`

- The sum is correct, in pages, and safe in call 76: no disk access, no lock, under `irq_save`.
- It is conservative when the store is blocked, inactive or sticky, at its maximum, or never sampled.
- The one exception is F6: the free count while FAT is still counting.

#### 5. Failure names

- Yes inside `w32_image_cache_image`'s main body and `map_relocated`.
- No for the two early `-EINVAL` returns, and as the loader's fallback string (F4).
- The per-task attribution (`w32_commit_refused_by`) can miss when another task is refused during the load
  (documented in the report). Such a miss only weakens the name, toward `copy` or `map`.

#### 6. The new tests

Each test fails on the parent and passes with the fix. Logs are in `build/codex/commitwaitrev/`.

| Test | Parent (949537be1 + the new test files) | Fix |
| --- | --- | --- |
| Win32 harness `--commitwait` (`core-*-commitwait.log`) | exit 1 at `kernel_commitwait_test.inc:83`: `status=0xc0000017 check=relocation-base-collision waits=0 growths=0` (the trial's fact) | exit 0, 8 PASS lines |
| same, sections part alone (scratch-only `CW_ONLY` switch in the parent copy) | exit 1 at `:134` (CreateFileMapping refused) | passes (in the full run) |
| same, paged part alone | exit 1 at `:197` (`w32_image_section_read` refused) | passes (in the full run) |
| Win32 harness default sequence (`core-fix-default.log`) | not run | exit 0, `w32 core: checks=732951 PASS` |
| `devices_test` | exit 134, assertion at `devices_test.c:351` | exit 0 |
| `pager_test` | exit 1, `FAIL ledger:845 pager_manager_ready(g_ticks)` | exit 0. Anticipation; growable 16384 pages (300 MiB free) and 258048 pages (2048 MiB free); `M4 pager checks=37237785` |
| `test_commit_admission.py` | FAILED (4 failures, 2 errors) | OK (6 tests) |
| `test_worker_loops.py`, `test_klog_formats.py` | not run | OK |

- The later sub-cases (MapViewOfFile COPY, VirtualProtect, the paged view fault) stop at the first refusal on
  the parent. They are behind the first failing check of their function, so they were not run on the parent
  separately here.
- The code confirms they would fail there: the old `map_view` (credit per page), `view_protect_inner` and
  `paged_page_in` refused with no wait.
- The tests can detect a wait under a section lock: the model refuses under any held kmutex. Their gaps are in
  F7.
- Not re-run here: dosvm (heavy), `test_kernel_loader`, `host_kmod_tests.sh`, the kernel-flag compile (kcheck).
  The implementer's logs are in `build/codex/cw/`.

### Must fix before merge

1. F1: pre-admit the module commitment before `kmod_plat_lock()`, or the lead records the decision to keep the
   wait under `kmod_lock`.
2. F2: re-scan or serialize in `w32_shared_map`.

### Should fix (may follow)

F3, F4, F5, F6, F7, F8.

### Verdict

**SHIP WITH FIXES**

## Round 2

Written 2026-12-09 (CET) on the lead's round 2 directive (`docs/directives/fx-commitwait.md`, 2026-12-09 18:43):
fix every finding of the review `build/codex/commitwaitrev-review.md` (verdict SHIP WITH FIXES). The review is
the "Review" section above. Base: round 1, 7757eb9f0. No commit, no QEMU, no
image build; nothing published. Round 2 logs are in `build/codex/cw2/`.

### Changes, per item of the directive

1. **Module loads admit before `kmod_lock` (review F1).** `kmod_bind` (`core/kmod.c`) sizes step 3 from the
   static manifest: `ceil(file_size / 4 KiB) + ro_pages + rw_pages`. When an unlocked read of the module state
   shows the module not LIVE, it admits that commitment with `kmod_plat_commit(need, true)` **before**
   `kmod_plat_lock()`. Under the lock:
   - A LIVE module is reused. The pre-admitted pages are released at `unlock:`.
   - A module that became non-LIVE between the read and the lock (an unload) drops the lock, admits with a wait,
     and restarts from step 1. This happens at most once; step 1 has no side effect on success.
   - Step 3 takes the pre-admitted pages. If the waiting admission was refused, it gets one non-sleeping retry
     (`kmod_plat_commit(need, false)`) before `KMOD_R_MEMORY`.
   - Every path that does not load (ASD skip, reuse, refusal, a lost race) releases the pages at `unlock:`.
   - `kmod_plat_commit(pages, wait)` (`kmod.h`, `kmod_platform.c`) is `ledger_admit(MM_MODULE, pages, wait)`.
   - No admission waits with `kmod_lock` held.
2. **One KUSER_SHARED_DATA section (F2).** `sections.c` keeps the section in `w32_shared_section` and no longer
   scans `w32_objects`.
   - The first `w32_shared_map` to finish its admission publishes its section.
   - A mapping that finishes later releases its own section and maps the published one.
   - Destroying the section clears the pointer.
   - Before, a process starting during the first one's pagefile wait created a second section. The tick
     publisher (`counter.c`) then wrote only the last frame, and the other process kept a frozen
     TickCount/InterruptTime page.
3. **A view fault waits without its view (F3).** `paged_commit` takes a mode: `PAGED_WAIT`, `PAGED_DEFER` or
   `PAGED_LAST`.
   - Section reads and relocation keep `PAGED_WAIT`. They hold no view, and the lock is released across the
     wait as in round 1.
   - A view fault uses `PAGED_DEFER`. `w32_view_access_once` releases `s->lock` and `v->active` and returns
     `PAGED_GROW`. `w32_view_access` then waits (`ledger_admit_wait`) with nothing held and faults again from
     the view lookup. VirtualProtect, unmap and the process's view teardown therefore see an idle view during
     the wait.
   - A wait that grew nothing, or `LEDGER_ADMIT_ROUNDS` passes, leaves one `PAGED_LAST` pass. That pass refuses
     with `-ENOMEM` and commits nothing.
   - A stopping process stops between passes with `-EINTR`. `pager_commit_wait` itself returns at the next
     10 ms tick once the current process is `PROC_STOPPING` (`proc_current_stopping`, `proc/process.c`), so a
     teardown does not wait up to 10 s.
4. **Image cache failure names (F4).** The two early `-EINVAL` returns in `imagecache.c` are now `process` (the
   process has no Win32 state) and `source` (no pending cache slot). `loader.c`'s `load_failure` gives:
   - `relocation-base-collision` only for `-EEXIST`;
   - `commit` when the task's refusal counter moved;
   - `memory` for any other `-ENOMEM`;
   - `image` otherwise.
5. **`map_view` reserves the address first (F5).** The view's credits are admitted after `ua_w32` has reserved
   the base, and a refusal releases the reservation. An EXACT (non-relocatable) load at a taken base is a
   collision (error 193) with no wait and no growth.
6. **Call 76 counts growable swap only after the final FAT count (F6).**
   - `struct pager_backend` gains `space_exact` (NULL means exact). `pagefile.c` answers it with
     `vfs_free_space_known`.
   - While the free count is still an upper bound, `space_sample` marks the sample unknown, so
     `pager_growable_pages` returns 0.
   - The manager samples again every `PAGER_SPACE_RETRY_MS` (1 s) until the count is final, then every 10 s as
     before.
   - `grow_one` is unchanged. It uses its own sample, and an extension that does not fit fails by itself.
7. **Tests (F7).**
   - The harness's modelled `pager_commit_wait` (`tests/host/win32/kernel_core_test.c`) runs a hook once inside
     the wait (`on_commit_wait`), standing for the tasks that run while the waiter sleeps. A per-owner limit
     (`commit_owner`) was added.
   - Its comment no longer claims that production never waits under a kmutex. It now says the model is
     stricter than `core/pager.c`, which refuses only under `preempt_holds` or a pager order level, and that the
     Win32 sites and module loads are held to the stricter rule.
   - New cases (table below):
     - two concurrent first KUSER_SHARED_DATA mappings;
     - another reader during a section read's and a view fault's wait;
     - a medium removed during either wait;
     - VirtualProtect and unmap during a view fault's wait;
     - an EXACT load at a taken base;
     - the module-load ordering in `kmod_unload_test.c`;
     - `pager_growable_pages() == 0` before the first sample and while FAT counts;
     - the admission's own anticipation: `ledger_admit`, not a direct `pager_anticipate` call.
8. **`ledger_admit` always ends (F8).** In `commit.h`, an invalid owner or a size beyond `INT32_MAX` is refused
   before any wait, and the retries are bounded by `LEDGER_ADMIT_ROUNDS` (64). The host `ledger_commit` model
   refuses an invalid owner too.
9. **LoadLibrary refused for commit gives ERROR_NOT_ENOUGH_MEMORY (8).**
   - `struct w32_services.image` (`sdk/win32/include/w32/services.h`) gains `uint32_t *status`.
   - `sdk/win32/services/ciuki.c` stores the kernel's NTSTATUS there.
   - `sdk/win32/ldr/loader.c` maps `STATUS_NO_MEMORY` to error 8 (reason `image-memory`). Every other status
     keeps 193 (reason `relocation-base-collision`, unchanged).
   - The kernel log's `error=` follows what the application sees (`load_error`: 8 for `STATUS_NO_MEMORY`, 193
     otherwise).
   - Host test in the SDK loader suite: `test_commit_refusal_is_not_enough_memory`, uncached and with the image
     cache.

Review F9 (the manager takes the drive's VFS lock every 10 s) needed no change. While FAT is still counting
(item 6), that sample now repeats every 1 s instead of 10 s; it reads the cached estimate and does no disk I/O.

ABI: `abi.h` is unchanged in round 2. `services.h` changed only a function-pointer parameter of the loader
services table and added no record or constant, so `abi_layout_test.c` needs no rows. No syscall or message
number is used.

### Host evidence: round 1 (7757eb9f0) vs round 2

Parent tree: `git archive 7757eb9f0` of `src tests/host apps sdk third_party/wine` into
`build/codex/cw2/parent`, plus `config/toolchain.json`. The new test files were copied in. Parent-only shims,
never part of the worktree:
- `pager_test` without `.space_exact`, with a local `PAGER_SPACE_RETRY_MS`;
- a `kmod_plat_commit` stub with the old one-argument signature that always waits;
- `CW_ONLY`, `CW_SKIP_ERROR`, `CW_SKIP_ACTIVE` and `PARENT` prints in the commitwait include, so that each
  later case runs alone.

| Case | Round 1 | Round 2 |
| --- | --- | --- |
| KUSER_SHARED_DATA: process B maps it during A's pagefile wait | exit 1: `sections=+2`, frames a=0x1001000 b=0x1000000, published 0x1001000 (B keeps a page nobody writes) | one section, one frame, the published one |
| vgui2-shaped relocated clone, store cannot grow | exit 1: `cw_error == 8` fails (`check=commit error=193`) | `check=commit error=8`, nothing committed |
| EXACT load at a taken base, 64 pages of headroom | exit 1: `status=0xc0000017 check=commit error=193 waits=1` (the pagefile grew for credits released at once) | `relocation-base-collision`, error 193, no wait |
| paged view fault, another fault reads the page during the wait | exit 1: `active_during_wait=1` | view not active during the wait; the other reader's page is used, nothing committed by the waiter |
| paged view fault, VirtualProtect + unmap during the wait | exit 1: VirtualProtect `0x80000011` (STATUS_DEVICE_BUSY), unmap `-16` (`-EBUSY`) | both succeed; the waiter commits nothing; the fault then finds no view |
| paged section read, another reader / removed medium during the wait | passes on round 1 too (it already released the lock there); new coverage only | pass: other reader's page used; `-ENXIO` |
| `pager_test`: growable pages while FAT counts | exit 1: `FAIL ledger:935` (counted while counting) | exit 0: 0 before the sample and while counting, 258048 pages 1000 ms after the count is final |
| `kmod_unload_test` `commit_before_lock` | 8 failures; 2 waits under `kmod_lock` | 2475 checks, 0 failures, 0 waits under the lock |
| SDK loader `test_commit_refusal_is_not_enough_memory` (uncached, cached) | FAIL both: `[win32] load pid=2 check=commit error=193`, SDK reason `relocation-base-collision`, `GetLastError()` 193 | OK both: error 8, then loaded after 1 growth |
| static audit `test_commit_admission.py` | FAILED (failures=4, errors=1) | OK (7 tests) |

### What to read on the next trial boot (round 2 additions)

- A LoadLibrary refused because commit could not grow: `[win32] load pid=N check=commit error=8`, and the
  application sees ERROR_NOT_ENOUGH_MEMORY. `check=relocation-base-collision error=193` now means a real base
  collision only. The other names are `memory`, `process`, `source` and `image`.
- Module loads: a `[pager] grow` may come before a module's `[kmod] load name=…` line, because the admission
  now precedes it. Other binds and unbinds no longer stall behind a load waiting for the pagefile.
- Every Win32 process sees TickCount/InterruptTime advance (one KUSER_SHARED_DATA section), also for processes
  started while the pagefile grows.
- Early after boot, while FAT counts its free clusters, call 76 counts no growable swap. The low-memory notice
  is conservative in that window: it may show earlier, never later.

### Decisions needed (lead / owner), round 2

1. `LEDGER_ADMIT_ROUNDS` = 64 bounds `ledger_admit`'s retries and a view fault's wait passes. Each round either
   grew the store or found the headroom free a moment before. Not tuned.
2. `PAGER_SPACE_RETRY_MS` = 1 s while FAT counts. In that window call 76 counts no growable swap; see the last
   point above. No exact sample exists before the count ends.
3. SDK loader: only `STATUS_NO_MEMORY` becomes error 8 (reason `image-memory`). Every other kernel image status
   still reports 193 with reason `relocation-base-collision`, as before (the 137-image corpus outcomes are
   unchanged). A finer mapping was not asked for.
4. The kernel log's `error=` now prints what the application sees (8 or 193) instead of always 193.
   `test_klog_formats.py` passes; any external log parser keyed on `error=193` for every refusal must accept 8.
5. Round 1's decision 1 (error code) is resolved by item 9, and decision 2 (waiting under `kmod_lock`) by
   item 1. Round 1's decisions 3–5 stand: waiting under the image build flag, `dosvm_admit`'s RAM rule, and the
   anticipation threshold.

### What remains after round 2

- `lwip/stack.c` still has no behavioural short-headroom test: no host harness links `net_stack_init`. The
  static audit pins `kmod_platform.c`'s `ledger_admit` call. `kmod_unload_test.c` tests `kmod_bind`'s ordering
  against the stubbed platform (wait outside the lock, reuse, refusal, lost race, release before the lock).
- Failure naming stays per task (round 1 note).
- QEMU and trial evidence: the lead's.

### Verification, round 2 (exact commands, exit codes)

All runs used `nice -n 19` with `timeout` (≤ 900 s), one at a time, and `ASAN_OPTIONS=detect_leaks=0` where ASan
is used. Logs are in `build/codex/cw2/`. Two scripts:
- `build/codex/cw2/buildcore.sh <tree> <out>` is `test_kernel_core.py`'s clang command;
- `dosvm.sh` (session scratchpad) is the `dosvm-setup` and `dosvm-default` groups of `host_kernel_tests.sh`.

| Command | Exit |
| --- | --- |
| `python3 scripts/test/kernel_unit_cc.py <file>` (build_kernel.py flags, 4 KiB frame limit) for kmod.c, kmod_platform.c, pager.c, fs/pagefile.c, proc/process.c, imagecache.c, win32/loader.c, sections.c, uaddr.c, dosvm_pool.c, lwip/stack.c, devices.c, win32/exception.c | 0 each (`kcheck.log`) |
| `ciuki-cc -O2 -Wall -Wextra -Werror -I sdk/sysroot-overlay/include -I src/kernel/include -I apps/desktop -I apps/libdeskui -I apps/files -I sdk/win32/include -c sdk/win32/ldr/loader.c -o build/i686check/sdk_win32_ldr_loader.o` | 0 |
| the same for `sdk/win32/services/ciuki.c` (`build/i686check/sdk_win32_services_ciuki.o`) | 0 |
| `buildcore.sh . build/codex/cw2/core` then `build/codex/cw2/core --commitwait` | 0, 0 (13 PASS lines, `core-commitwait.log`) |
| `build/codex/cw2/core` (full default sequence) | 0 (`w32 core: checks=733755 PASS`) |
| `clang … tests/host/pager_test.c -o build/codex/cw2/pager_test` (host_kernel_tests.sh flags) then `pager_test` | 0, 0 (`M4 pager checks=37237814`, 5 fx-commitwait PASS lines) |
| `bash scripts/test/host_kmod_tests.sh --skip-h1 --group kmod-loader-fixture --group kmod-loader-lifecycle --group kmod-loader-kernel-compile` | 0 (`kmod_unload: 2475 checks, 0 failures`; waits under the lock: 0) |
| `python3 -B -m unittest discover -s tests/host -p test_commit_admission.py` | 0 (7 tests OK) |
| `python3 -B -m unittest tests.host.win32.test_kernel_loader.KernelLoaderTests.test_commit_refusal_is_not_enough_memory` | 0 (22 s; uncached and cached: `error=8`, loaded after 1 growth) |
| the two corpus tests of `test_kernel_loader` (kernel personality, image cache) | 0 (137/137; image cache 137/137 same outcomes) |
| `python3 -B -m unittest tests.host.win32.test_kernel_loader` (whole suite, worktree without `build/external/wine-10.0`) | 1: 24 tests, 12 OK, 2 skipped, 10 errors, all `FileNotFoundError …/build/external/wine-10.0/include/objbase.h` (missing input, as in round 1) |
| the same 10 tests, in two runs of 5, with `build/external/wine-10.0` temporarily linked to the main checkout's staged copy (read-only; link removed afterwards) | 0, 0 (5 tests OK in 446 s, 5 tests OK in 456 s; `loader-wine1.log`, `loader-wine2.log`) |
| `python3 -B -m unittest tests.host.win32.test_kernel_core` (13 `COMMITWAIT_LINES`) | 0 (13 tests OK) |
| `clang … tests/host/devices_test.c …` (host_kernel_tests.sh command) then `devices_test` | 0, 0 |
| `bash dosvm.sh .` | 0 (`dosvm host tests: PASS (206029570 checks)`) |
| `python3 -B tests/host/test_worker_loops.py` | 0 (4 tests OK) |
| `python3 -B tests/host/test_klog_formats.py` | 0 (3 tests OK) |
| `bash scripts/test/host_kernel_tests.sh --abi` | 0 (`abi layout: PASS (5467 …)`, devctl, desk opcodes) |
| `python3 scripts/gen_api_reference.py` | 0; no file changed |
| parent (round 1) runs, `build/codex/cw2/parent`: commitwait cases shared/image/exact/paged/protect, `pager_test`, `kmod_unload_test`, `test_commit_refusal_is_not_enough_memory`, `test_commit_admission.py` | 1 each (table above) |

Deskui, the compositor and `apps/libdeskui` were not touched.

### Files, round 2

- Kernel: `core/{kmod.c,kmod_platform.c,pager.c}`, `fs/pagefile.c`, `proc/process.c`,
  `proc/win32/{sections.c,imagecache.c,loader.c}`, `include/ciuki/{commit.h,kmod.h,pager.h,process.h,w32_objects.h}`.
- SDK: `sdk/win32/include/w32/services.h`, `sdk/win32/services/ciuki.c`, `sdk/win32/ldr/loader.c`.
- Tests: `tests/host/{kmod_unload_test.c,pager_test.c,test_commit_admission.py}`,
  `tests/host/win32/{kernel_commitwait_test.inc,kernel_core_test.c,kernel_loader_bridge.c,kernel_loader_main.c,test_kernel_core.py,test_kernel_loader.py}`.
- Docs: `docs/design/boot-memory.md` (round 2 paragraph), `docs/design/low-resource-warnings.md` (growable swap
  counted after the final FAT count), `docs/validation/fx-commitwait.md` (the review and this section).
- Evidence: `build/codex/cw2/*.log`; the parent-only probe copy is
  `build/codex/cw2/parent-probe-kernel_commitwait_test.inc`. The parent tree and the test binaries were deleted
  after the runs.
