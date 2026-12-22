# fx-hllows: residual Low findings of the Half-Life rounds

Directive: [fx-hllows](../directives/fx-hllows.md) (hlslow review r2 Low 1, hlperf4 review r3 Low 2).
Host evidence only. Commands, exit codes and logs are in `build/codex/hllows-report.md`. Host decoding of
command buffers and the pager's storage model is not hardware evidence.

## 1. Savage second-lock loss (Mesa core patch 0021)

### Sources

* Mesa 7.11.2 ([release tarball](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
  vendored in `third_party/mesa-7.11.2` and pinned by `tests/host/test_mesa_core_d3dbeta.py`;
  [tag on GitLab](https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri)).
  Line numbers are those of the vendored release files:
  * `savage/savagetex.c:999-1076` `savageUploadTexImages` takes the lock (1006), allocates, updates
    the LRU and unlocks (1031), then locks again for the upload (1042 or 1046) and unlocks (1069).
    The DRM 2.3 branch reads `t->base.heap->heapId` (1041) between the two sections.
  * `savage/savage_xmesa.c:824` `savageGetLock` calls `drmGetLock` and then ages every texture heap
    whose global age moved. A heap change by another context is seen only at a contended lock.
  * `common/texmem.c:275-299` `driSwapOutTextureObject` frees `memBlock`, sets `t->heap = NULL` and
    marks every image dirty.
  * `savage/savagetex.c` callers of `savageUploadTexImages` (1190, 1443, 1617) program `texAddr` from
    `t->setup.physAddr` and read `t->base.heap->heapId` (1392, 1577, 1728), also after the
    `heap == -1` return (1016-1018).
  * `savage/savageioctl.h:152-166` `savageAllocCmdBuf` may call `savageFlushCmdBuf`, which takes
    `LOCK_HARDWARE` (`savageioctl.c:634-641`). The DRM lock is not recursive, so
    `savageFlushVertices` cannot run inside a critical section. `savageFlushCmdBufLocked`
    (`savageioctl.c:542-631`) submits under the caller's lock; its `savageEmitOldState`
    (`savagestate.c:1414`, `savageEmitOldRegs` 1276) allocates into the just-emptied buffer.
  * `savage/savagestate.c:1232-1243` `savageDDUpdateHwState` flushes vertices, validates the texture
    state and clears `new_state`; `savagetris.c:786-796` `savageRunPipeline` validates before it
    tests `Fallback`; `savagetex.c:1794-1797` `savageUpdateTextureState` clears
    `SAVAGE_FALLBACK_TEXTURE` first.
  * Non-resident objects in the other DRI1 drivers of the release: `r128/r128_texstate.c:512-521`
    returns `GL_FALSE` when `memBlock` is NULL after the upload and `:641-644` sets
    `R128_FALLBACK_TEXTURE`; `mga/mga_texstate.c:761-766` and `:897` likewise; `i810/i810texstate.c:552`
    returns `GL_FALSE` and its caller sets `I810_FALLBACK_TEXTURE` (642, 649).
* libdrm 2.4.110 (`third_party/libdrm-2.4.110/xf86drm.c:1925-1942`): `drmGetLock` repeats
  `DRM_IOCTL_LOCK` until the kernel grants the lock, so another context that asks for it while a
  context holds it waits; `third_party/libdrm-headers/xf86drm.h:522-550` (`DRM_LIGHT_LOCK`,
  `DRM_UNLOCK`) take the ioctl path only on contention.
* This port (`sdk/mesa/dri_platform.c:29-38`, `sdk/mesa/drivers/savage/savage.c:149-160`): the
  lock word is the context's SAREA; every submission clears it, so the next `LOCK_HARDWARE` takes
  the contended path (the 2D owner used the engine in between).

### Implementation (round 2, lead decision 2)

* `savageUploadTexImages` calls `savageFlushVertices` before its only `LOCK_HARDWARE`. The
  residency check, the allocation (`fresh`), `driUpdateTextureLRU`, the fresh or pending
  `savageFlushCmdBufLocked`, the uploads and `cm_texture_update` run under that lock, and the
  function unlocks once at its end (or after a failed allocation). No lock is taken inside, so no
  other context can age the block out between the allocation and the upload. Round 1's retry, its
  `again:` label and the second-lock guard are gone.
* The three callers (`savageUpdateTex0State_s4`, `savageUpdateTex1State_s4`,
  `savageUpdateTexState_s3d`) test `t->base.memBlock` and `t->base.heap` after the upload. If either
  is NULL (a failed allocation, upstream's `heap == -1`), they set `SAVAGE_FALLBACK_TEXTURE` and
  return before the `heapId` read and the unit's register programming, as r128/mga/i810 do. The
  draw is textured by swrast from Mesa's images; the next texture validation clears the fallback
  and retries the allocation.
* Patch 0021 was regenerated as before (`diff -u` of the 0018 view against the 0018+0021 view,
  `a/`/`b/` labels, blank context lines without the leading space). It applies with `--fuzz=0` and
  gives a byte-identical generated `savagetex.c`. The `CORE-PATCHES.md` row and the 0021 section
  describe the change.

### Results (x86_64 ASan/UBSan/LSan and i386 ASan/UBSan/LSan, chips 2 and 7)

Fixtures in `tests/host/mesa_hlslow.inc`; `tests/host/mesa_savage_test.c` wraps `drmGetLock`
(B runs at A's lock points) and `driAllocateTextureOrdered` (observes A's allocation, injects
`heap == -1`).

| Row | What it proves | Fixed tree |
| --- | --- | --- |
| `light_eviction(chip, 2)` "B cannot interleave" | B's real allocations (6 objects, second GL thread) run at every lock point of A's upload; every acquisition by A reaches `drmGetLock` while armed. B overwrites A's old block (0x33 asserted). A's upload has exactly one lock point, before its allocation; the allocation and the transfer share it; the transfer writes A's own block whole (16 KiB) after A's buffered CMDBUF; the next draw's decoded `texAddr` samples A's updated corner and untouched texels | PASS |
| `light_eviction(chip, 3)` "double steal" | Round 1's double-steal probe as a regression row: two B passes per lock point. `heap` and `memBlock` stay set, same oracle | PASS |
| `light_unresident(2, 0)`, `(7, 0)`, `(7, 1)` | Injected `heap == -1` at the S3D caller and both S4 callers: no `heapId` read, `SAVAGE_FALLBACK_TEXTURE` set, the draw is rendered by swrast (`software_spans` +1, no hardware draw); after the next validation the fallback is clear, the object is resident and the hardware draw samples it | PASS |

Negative controls (each row run alone; the variant's generated `savagetex.c` linked before the
library):

| 0021 variant | interleave | double | unresident (S3D, S4 u0, S4 u1) |
| --- | --- | --- | --- |
| fx-hlslow (pre-round 1) | UBSan NULL `driTexHeap` member access in the caller | same | same, all three callers |
| round 1 (retry once) | same: the retry's second lock loses the block again | same | same |
| round 2 without the caller guards | PASS | PASS | UBSan NULL read in all three callers |
| round 2 with the two-section upload restored | assertion: a second lock point follows A's allocation, B takes the block there, no transfer (the guarded callers fall back) | same | PASS |

With the round 1 driver compiled without sanitizers, as in production, the interleave and double rows
end in a SEGV at address 0 in the callers. The finding was therefore a crash, not the "stale
sample" of the review's reading (lead decision 3); the hlslow r2 review text is unchanged evidence.

Not covered: a draw already buffered by A that names a block which B evicts later, before A
submits it, still samples B's texels. That is DRI1's shared-heap protocol (the global LRU and the
aging at the next contended lock), unchanged by this patch and unrelated to the upload window. In
CiukiOS, WGL serializes GL entry, so B can run only between A's GL calls.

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
* a published growth clears the flag only when it reaches `trim_extents`, the most the file can hold
  after the failed call (lead fix of review r1 finding 1, `partial_release_retry` in `pager_test.c`),
  and a successful release clears it.

Two additions of the same class, separable and each covered by its own test and mutant; the lead
kept both in round 2 (decision 1):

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
