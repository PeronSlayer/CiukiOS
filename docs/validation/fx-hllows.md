# fx-hllows: residual Low findings of the Half-Life rounds

Directive: [fx-hllows](../directives/fx-hllows.md) (hlslow review r2 Low 1, hlperf4 review r3 Low 2).
Host evidence only. Commands, exit codes and logs are in `build/codex/hllows-report.md`. Host decoding of
command buffers and the pager's storage model is not hardware evidence.

## 1. Savage second-lock loss (Mesa core patch 0021)

### Sources

* Mesa 7.11.2 ([release tarball](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
  vendored in `third_party/mesa-7.11.2` and pinned by `tests/host/test_mesa_core_d3dbeta.py`;
  [tag on GitLab](https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri/savage)):
  * `savage/savage_xmesa.c:824` `savageGetLock` calls `drmGetLock` and then ages every texture heap
    whose global age moved. A heap change by another context is seen only at a contended lock.
  * `common/texmem.c:275-299` `driSwapOutTextureObject` frees `memBlock`, sets `t->heap = NULL` and
    marks every image dirty.
  * `savage/savagetex.c` callers of `savageUploadTexImages` (vendored lines 1190, 1443, 1617) then
    program `texAddr` from `t->setup.physAddr` and read `t->base.heap->heapId` (1392, 1577, 1728).
  * `savage/savageioctl.h:152-166` `savageAllocCmdBuf` may call `savageFlushCmdBuf`, which takes
    `LOCK_HARDWARE` (`savageioctl.c:634-641`). The DRM lock is not recursive, so
    `savageFlushVertices` runs between the two locks of the upload. That is the window in which
    another context can take the block.
  * `savage/savagestate.c:1232-1243` `savageDDUpdateHwState` flushes vertices, validates the
    texture state and clears `new_state`, so the object is not revalidated before the current draw.

### Implementation

As the directive states: `again:` before the first `LOCK_HARDWARE` resets `fresh`. The guard after
the second lock unlocks and, if `!retried++`, goes back to `again`, so the block is reallocated,
the command buffer is flushed and the upload is whole before the draw. Patch 0021 was regenerated
the way the earlier patches were made (`diff -u` of the 0018 view against the 0018+0021 view,
`a/`/`b/` labels, blank context lines without the leading space). It applies with `--fuzz=0` and
gives a byte-identical generated `savagetex.c`. The `CORE-PATCHES.md` row and the 0021 section
were updated to match.

### Results

* Fixture `light_eviction(chip, 2)` (`tests/host/mesa_hlslow.inc`; chips 2 and 7; x86_64 and
  i386; ASan/UBSan/LSan): a `--wrap=drmGetLock` hook runs context B's real allocations on a second
  GL thread at A's second lock. A loses its block, retries at another address, submits its buffered
  draws before the whole 16 KiB upload, and the next draw's decoded `texAddr` samples A's texels:
  the updated 16×16 corner and the untouched rest, never B's.
* Negative control (HEAD's 0021, no retry): the run fails on both chips. The finding was worse than the
  review's "stale address" reading. The callers read `t->base.heap->heapId` with `heap == NULL`: UBSan
  reports a NULL member access in `savageUpdateTexState_s3d`/`savageUpdateTex0State_s4`, and with
  the driver built without sanitizers it is a SEGV at address 0, so the process crashes.
* Probe (scratch, not committed): B takes the block again at the retry's second lock. The patch,
  as prescribed, returns after one retry and reaches the same NULL read (UBSan, both chips). Two
  consecutive losses need B to allocate inside A's unlocked window twice in a row. This is still
  open: see decisions.

## 2. Swap-file tail after a failed trim (`src/kernel/core/pager.c`)

### Sources

* Windows 98 Resource Kit (owner's copy, read locally, not reproduced), chapter 26:
  `wrkc26_3.htm` "Optimizing the Swap File": the swap file is dynamic, shrinking or growing with
  the operations performed and the available disk space. `wrkc26_9.htm` lists "Swap file size"
  separately from "Swap file in use", so the file's size can differ from what it holds.
* Linux FAT truncation (v6.1.100): `fat_free` in
  [`fs/fat/file.c`](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/fs/fat/file.c?h=v6.1.100)
  detaches the tail (a new end-of-chain entry, or a cleared start cluster) before `fat_free_clusters`
  ([`fs/fat/fatent.c`](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/fs/fat/fatent.c?h=v6.1.100))
  frees it. CiukiOS `pf_shrink` (`fs/pagefile.c:220-236`) does the same in 1 MiB steps, so a
  failure can leave part of the tail, and a trim to the length the file already has changes nothing.

### Implementation

As the directive states:

* `trim_pending`/`trim_after` in the pager state;
* `shrink_one` arms them on failure (`trim_after` measured from completion);
* the manager step retries under the idle, `!inflight` and `!reclaim_writeback_waiting()` gate,
  with `shrinking` set, then samples space and reports progress;
* a published growth clears the flag, and so does a successful release.

Two additions of the same class, separable and each covered by its own test and mutant (see
decisions):

1. **Failed release.** A release trim that fails after a failed growth (`grow_for`) also arms the
   retry. A growth that published extents no longer clears a flag that its own failed release has
   just set.
2. **Pre-growth retry.** `grow_for` runs the pending retry before its space sample and admission,
   once `trim_after` has passed. The admission charges every extent as new clusters, but `pf_grow`
   adopts the kept tail without allocating it. A probe of the directive's fix alone (scratch)
   started page-out demand 1 s after a failed trim at the minimum, with free space = reserve +
   2 MiB. It measured 10 refusals in 300 s, growable commit 0 throughout, no retry (every refused
   growth resets the idle clock) and the tail still held.

The shared `retry_trim()` performs the retry. `include/ciuki/pager.h` documents that shrink is
called again with the same extents. No new log line, so the log schema is unchanged.

### Results (x86_64 and i386, ASan/UBSan/LSan)

| Test | Result | With the fix removed |
| --- | --- | --- |
| `idle_trim_retry`: failed trim at the minimum, retried only after `GROW_RETRY_MS` from completion and only while idle with no I/O, tail released and space sampled before any growth | PASS | no retry (`no-idle-retry` mutant) |
| `release_trim_retry`: failed growth whose release fails at the minimum | PASS: tail released 30 s later, no growth | tail of 15 MiB held (`no-release-arming`) |
| `demand_trim_retry`: demand before the idle retry, nearly full volume | PASS: 1 refusal, tail released and growth admitted at +31 s | refused on every attempt, tail held (`no-growth-retry`) |

M4 counters are unchanged: 12,250 / 13,873 / 17,042 page-outs at 128/256/512 MiB, with zero commit waits.
