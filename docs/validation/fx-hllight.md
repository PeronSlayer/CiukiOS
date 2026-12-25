# fx-hllight: GPU-ordered Savage texture uploads, submission cost, AGP heap statistics

Directive: `docs/directives/fx-hllight.md` (trial upd14m, boot 206; T23, SuperSavage IX,
1024x768x16, agp=1). Base: `wt/hllows` at `1d1ded467`; Part 1 at `ce7a49cec`; Part 2 (review r1,
`build/codex/evidence/hllight-review-r1.md`: the fold, the owner tests, Lows 3-7) on top of it.
Host evidence only (no QEMU, no image).

## 1. Sources

| Source | Version, pin | Used for |
| --- | --- | --- |
| Mesa `src/mesa/drivers/dri/savage/savagetex.c` | 7.11.2, [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2), SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` (vendored in `third_party/mesa-7.11.2`) | tile tables `tileInfo_pro` 67-73 and `tileInfo_s3d_s4` 82-88 (16-bit: 64x16 texel tiles of 2 KiB, 8x8 or 4x8 subtiles; 32-bit: 32x16); family choice 917-920 (`chipset <= S3_SAVAGE4` uses `tileInfo_s3d_s4`); `savageUploadTexLevel` 233; `savageMarkDirtyTiles` 409; `savageUploadTexImages` 999, and its wait before every dirty upload at 1039-1049 (`savageWaitEvent` on the heap timestamp with DRM 2.3, else `savageFlushCmdBufLocked` + `WAIT_IDLE_EMPTY_LOCKED`) |
| Mesa `savagestate.c` | 7.11.2 | `savageUpdateRegister_s4` 1355-1380 and `_s3d` 1382-1386: after an upload with an unchanged address the texture address is re-emitted "to flush texture caches" |
| Mesa `savageioctl.c` | 7.11.2 | `savageSwapBuffers` 440-474: one frame in flight (wait for the previous swap's event) |
| Mesa `src/mesa/drivers/dri/i915/intel_tex_subimage.c`, `intel_blit.c`, `intel_context.c` | 7.11.2, same archive | the busy-texture pattern: `intel_flush` at 66 submits the current batch, `drm_intel_bo_busy(dst_bo)` at 91 selects a temporary buffer, `intelEmitCopyBlit` at 176 writes the blit into the next batch (`intel_blit.c` 90; `intel_batchbuffer_require_space` 140, the `XY_SRC_COPY_BLT` 192-205, `intel_batchbuffer_emit_mi_flush` 207; ROP `GL_COPY` = `0xCC` at 51): no exec, fence or event of its own; `intel_flush` itself at `intel_context.c` 516 |
| Mesa `src/mesa/drivers/dri/common/texmem.c` | 7.11.2 | `driTexturesGone` 374 (placeholder `CALLOC` + `mmAllocMem` at 399-414, `reserved` only when `in_use`); `driAgeTextures` 430-470 (reset at 461) ("Loop or uninitialized heap detected. Reset." -> `driTexturesGone(heap, 0, heap->size, 0)`); `driAllocateTexture` 494-625 (no-eviction pass over every heap, then the duty-sorted eviction pass that destroys placeholders: "If this is a placeholder, there's no need to keep it") |
| Linux savage DRM `savage_bci.c`, `savage_state.c`, `savage_drv.h` | v6.1.100 (`third_party/linux-savage-drm`, `UPSTREAM.json`) | `savage_bci_emit_event` 179-215 (the `BCI_CMD_WAIT|BCI_CMD_WAIT_2D|BCI_CMD_WAIT_3D` word composed at 201-208 before the event); the same wait inside a command stream at `savage_state.c` 54, 80, 277; the bits at `savage_drv.h` 426-428; `savage_dispatch_clear` 835, `savage_dispatch_swap` 916 (the 2D sequences the port already emits; swap as the EXA copy, PATCHES.md item 5) |
| xf86-video-savage `src/savage_exa.c` | 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream`) | `SavagePrepareCopy` 352-398 / `SavageCopy` 401-428 (plane mask, SBD E4/E5, PBD E2/E3, `BCI_CMD_RECT | XP | YP | DEST_PBD | SRC_SBD_COLOR`, ROP, then `BCI_X_Y(src)`, `BCI_X_Y(dst)`, `BCI_W_H`); `SavageSetBD` 204-245 (linear: `BCI_BD_BW_DISABLE`, bpp, stride in pixels, `TILE_NONE`); alignment 145-159 (pitch 32 bytes untiled, offset 16 bytes on the SuperSavage/2000 or 8, maxX/maxY 4096) |
| xf86-video-savage `src/savage_xaa.c` | 2.3.9, same tree | `SavageSetupForScreenToScreenCopy` 448-470 / `SavageSubsequentScreenToScreenCopy` 473-516: the XAA form of the same blit (`BCI_CMD_RECT | DEST_PBD_NEW | SRC_SBD_COLOR_NEW`, the descriptors inline after the command, then `BCI_X_Y(src)`, `BCI_X_Y(dst)`, `BCI_W_H`, positive directions for non-overlapping areas). Not used: the owner's framing check already accepts EXA's register form (the SWAP port), and the copy's source and destination never overlap |

## 2. A: GPU-ordered texture uploads

### Cause (trial fact 3)

GoldSrc's multitexture lightmap path binds a lightmap block, updates its dirty rows with
`glTexSubImage2D` and draws; the block was read by the draws queued just before. Patch 0021
submits those readers before the upload (verified reader tickets, fx-hlslow), and the owner's
`mesa_transfer` then waited for the last reader's ticket (`mesa_upload_wait`), which is the batch
just submitted: almost a full drain each time (trial: 130-470 waits per second, 170-340 ms of
blocked game thread). Upstream Mesa savage waits for an idle engine (or the heap timestamp)
before every dirty upload (savagetex.c 1039-1049), so the wait itself is upstream's; the owner
decision of 2026-12-22 replaces it with a GPU-ordered upload, the i915 busy-texture pattern.

### Design (`src/kernel/drivers/video/s3savage/texture_stage.h`)

- Each application client's staging ring is carved from the end of its card texture heap at
  OPEN (`savage3d_owner.c mesa_open`): an eighth of the heap rounded down to 64 KiB, at most
  512 KiB, only while the heap keeps `SAVAGE3D_TEXTURE_MIN`; layout `[texture heap][guard page]
  [ring][last page]`. The QUERY/OPEN answer and Mesa's `textureSize` are the reduced heap, so no
  client texture or upload can name the ring (the verifier bounds every footprint to
  `[texture, texture + texture_bytes)`), and the guard after the heap is written and checked as
  before (`mesa_guards`). The desktop's animation client keeps its whole heap (no ring).
- `mesa_transfer` (owner, card heap writes only): when the range's reader ticket is newer than
  the engine's done ticket, or a pending staged copy writes it (Part 2, step 6a), and none of its
  pages waits for lazy zeroing (`lazy_clean`), it calls
  `savage3d_mesa_stage_upload`: retire slots whose copy ticket passed, reserve contiguous room
  (2 KiB units, at most `SAVAGE_STAGE_SLOTS` = 256 live copies, a record at most half the
  ring), build and check the copy words (source inside the ring, destination inside the
  client's card texture heap, no overlap, 16-byte aligned offsets, dword multiple, 16/32 bpp,
  at most one 256 KiB record), check the owner's framing (`savage2d_drm_validate_chip`),
  resume the retained claim, check device liveness (`0x48c40` all-ones -> `-EIO`), store the
  bytes through the write-combined alias (`write_block`, 64 KiB windows) or the uncached word
  stores, park. Nothing is queued: the copy joins the client's pending prefix (Part 2, below),
  its slot carries ticket 0 until the prefix is emitted (an unemitted slot never retires), and
  the pages age to the ticket of the batch that carries it (`mesa_drm_texture_written`), so a
  later direct CPU write of them waits for the copy.
- Words of one run of staged copies (`savage_stage_words`): the head `0xc0030000` (wait 2D and
  3D, Linux `savage_drv.h` 426-428) and `0x960100d7, ~0` (plane mask), then per copy, for the
  full 2048-byte rows and for the rest row: `0x960400e2, dst, BD, src, BD` (E2/E3 PBD, E4/E5
  SBD; the port's one-packet form of EXA's two `BCI_SET_REGISTER` packets, as the SWAP port,
  owner.c `mesa_packet_size`), `0x4bcc0900` (`RECT | XP | YP | ROP 0xCC | DEST_PBD |
  SRC_SBD_COLOR`), `0`, `0`, `H << 16 | W`; `BD = 0x10000000 | bpp << 16 | 2048 / pixel`
  (linear, `TILE_NONE`). `SAVAGE_STAGE_WORDS` = 21 for one copy with its head; a prefix holds
  at most 16 copies (`SAVAGE_STAGE_PREFIX_WORDS` = 292 words with the closing wait).
- Ordering: the readers are in earlier, already fenced batches (patch 0021's flush, as i915's
  `intel_flush`); the head's wait orders the copies after them and after any 2D work, the
  closing `0xc0030000` keeps the control's 3D words from starting before the copies end (the
  `MI_FLUSH` counterpart); Mesa re-emits the texture address after every upload (savagestate.c
  1355-1386), which flushes the texture cache in that same command buffer. Copies of one client
  keep their prefix order, then ticket order through the FIFO ring, so two staged updates of the
  same page land in order.
- Fallback (unchanged reader-ticket wait), counted by cause (Low 3): `stage_full` (no ring room
  or slot after the prefix was sent and the ring polled, retired and retried once, Low 4),
  `stage_skip` (no retained claim, a lost or quarantined engine, stale lazily zeroed pages),
  `stage_unaligned` (a range the copy cannot take: 16-byte alignment, a record larger than
  half the ring). No ring (the desktop's client), the AGP heap (not a 2D destination) and no
  pending reader or copy: the direct path, as before.
- Families: the 2D copy moves bytes; Mesa has already laid the texels out in the family's tile
  layout (`tileInfo_pro` or `tileInfo_s3d_s4`), so every family the port supports (Savage3D,
  MX/IX, Savage4, ProSavage/Twister/ProSavageDDR, SuperSavage) takes the same words; the
  smallest upload unit is a 64-byte subtile, so Mesa's ranges are always 16-byte aligned.
  The model below runs all seven chip tags.

### Part 2: the fold (review r1 finding 2, section 6)

Part 1 queued each staged copy as its own fenced batch (32 extra batches per frame in the
model). Part 2 folds them into the client's next command buffer, as Mesa i915 writes the blit
into the batch after `intel_flush`. No ABI change; patch 0021's pre-upload flush stays.

| Step | Where | What |
| --- | --- | --- |
| 1-3 | `savage3d.c savage3d_mesa_stage_upload`, `texture_stage.h savage_stage_prefix_add` | store into the ring, append the copy (and its destination range) to the pending prefix, slot ticket 0 |
| 4 | `savage3d_owner.c mesa_submit`/`mesa_submit_more` -> `mesa_stage_prefix`, `savage3d_mesa_queue_prefixed` (`_scanout_prefixed`) | the closed prefix (head, copies, `0xc0030000`) is fed in front of the first submission of the client's next control, under the same resume; a control that submits nothing leaves it pending; a failed submission drops it |
| 5 | `mesa_control_run` -> `mesa_stage_emitted` | at the control's end, if its stream is still open, a fenced one-word `0xc0030000` closes it; the copies' slots and pages age to `drm_tail`, the control's final ticket (`savage3d.c mesa_queue` reads the tail before `mesa_park`, Low 6) |
| 6a | `mesa_transfer` | an upload overlapping a pending copy is staged behind it even with no reader in flight; if it cannot be staged, the prefix goes first as its own fenced batch, then the reader/copy-ticket wait and the direct store. Part 3 (review r2 finding 1): after any staging attempt that did not store, the pages' ticket is read again, because a flush here or inside `mesa_stage_upload` (6c) aged them to its batch; the wait reaches that batch and the store follows the flushed copy |
| 6b | `mesa_transfer` | any other transfer of the client (READ of any plane, plane UPLOAD, AGP upload) sends the prefix first |
| 6c | `mesa_stage_upload` | a full prefix (16 copies), ring or slot table: send the prefix, poll, retire, retry once, then count `stage_full` (the upload then waits for the re-read ticket, 6a) |
| 6d | `mesa_present_source` | a presentation sends the prefix first |
| 6e | `mesa_poll` (`savage3d_mesa_poll_held(d,keep)`) | the claim's hold expiry sends the prefix as its own batch and keeps the claim |
| 6f | `mesa_close` -> `mesa_stage_close` | close sends the prefix before the close's sync; without a retained claim a closing client drops it (no new claim is entered for it) |
| 6g | `mesa_stage_flush`, `mesa_stage_fed` | a lost or quarantined engine, a refused resume (generation change: `fbdev.c fbdev_render3d_resume` returns `-EIO`) or a refused submission drops the prefix: nothing executes, the ring's slots return, the heap keeps its old texels |
| 7 | `[3d] driver-stage`, `[3d] driver-stage-wait`, close `[3d] mesa stage`/`stage-fold` | `staged`, `folded`, `flushed`, `dropped`, `retired`; `stage_full`/`stage_skip`/`stage_unaligned` |

### Upstream deviation (recorded in `third_party/mesa-7.11.2/CORE-PATCHES.md`)

No Mesa unit changed: Mesa still calls the port's upload (`cm_texture_update`) exactly where
patch 0021 does. The deviation is in what the CiukiOS kernel does with it: upstream waits for
the engine before the CPU writes a dirty texture, CiukiOS queues the bytes behind the readers,
in front of the client's next command buffer (the i915 pattern). The Linux DRM side (verified
words, no fence of their own inside a control) is `third_party/linux-savage-drm/PATCHES.md`
item 8.

### Host model (`tests/host/mesa_hllight.inc`, `mesa_savage_test hllight`)

Real Mesa 7.11.2 savage driver + patch 0021, the pinned verifier (`mesa_drm.c`) and the
production `texture_stage.h`, under a timed serial GPU queue: a batch starts when the engine
is free and its words have arrived, lasts 2 us + draws x gpu_draw (+ 0.005 us per copied byte),
and its packets are decoded when it starts; the owner's 64-batch ring makes credit waits; Mesa's
swap throttle makes event waits. CPU costs: 10 us per draw, 350 us per control plus 0.11 us
per word (trial ~350 us per DRM submission; fx-q3submit 0.11 us a word), both before the words
reach the engine; 0.005 us per stored byte; per staged copy `stage_us` (45 us: a submission on
a retained claim, `docs/validation/fx-q3cpu3.md` line 139's "at most about 40 us a submission" plus 24 words; 240 us: the menu's whole
`submit_us` per control, the pessimistic bound). Workload (trial fact 3): 1,000 draws per
frame alternating a lightmap block (8 blocks of 128x128 RGBA4) and a base texture, a flush
every 64 draws, 32 row-band updates per frame (2-16 rows, full width, the block the previous
lightmap draw read), ~189 KiB per frame (~5.9 KB per upload; trial ~5 KB, 2.1-4.0 MB/s).
Oracle: at every lightmap draw the GPU decodes 256 texels of the sampled block (independent
tiled decoder) and compares them with the image the GL program had when it issued the draw.

Three policies (Part 2 adds `fold`): `wait` (the reader-ticket wait before the store, the
code before this lane), `stage` (Part 1: the copy as its own fenced batch, `stage_us` each) and
`fold` (Part 2: the stored copy pends and rides the next control's first submission; a
stored copy costs its bytes plus 10 us of owner work, `HL_CPU_FOLD`, and no batch). Results
(`python3 -B tests/host/test_mesa_savage.py`, ASan, 2026-12-22; steady state = frames 2-7):

| chip | gpu_draw, stage_us | wait: batches/frame, frame ms (fps) | stage: batches/frame, frame ms (fps) | fold: batches/frame, frame ms (fps) |
| --- | --- | --- | --- | --- |
| 1 Savage3D | 12, 45 | 49, 46.91 (21.3) | 81, 39.10 (25.6) | 49, 38.02 (26.3) |
| 2 MX/IX | 12, 45 | 49, 46.95 (21.3) | 81, 39.13 (25.6) | 49, 38.06 (26.3) |
| 2 MX/IX | 24, 45 | 49, 56.49 (17.7) | 81, 39.13 (25.6) | 49, 38.06 (26.3) |
| 2 MX/IX | 12, 240 | 49, 46.95 (21.3) | 81, 45.37 (22.0) | 49, 38.06 (26.3) |
| 3 Savage4 | 12, 45 | 49, 45.74 (21.9) | 81, 37.92 (26.4) | 49, 36.85 (27.1) |
| 4 ProSavage | 12, 45 | 49, 45.74 (21.9) | 81, 37.93 (26.4) | 49, 36.85 (27.1) |
| 5 Twister | 12, 45 | 49, 45.74 (21.9) | 81, 37.92 (26.4) | 49, 36.85 (27.1) |
| 6 ProSavageDDR | 12, 45 | 49, 45.72 (21.9) | 81, 37.91 (26.4) | 49, 36.83 (27.2) |
| 7 SuperSavage | 12, 45 | 49, 45.74 (21.9) | 81, 37.92 (26.4) | 49, 36.85 (27.1) |
| 7 SuperSavage | 24, 45 | 49, 55.29 (18.1) | 81, 37.92 (26.4) | 49, 36.85 (27.1) |
| 7 SuperSavage | 12, 240 | 49, 45.74 (21.9) | 81, 44.16 (22.6) | 49, 36.85 (27.1) |

- `wait`: 32.0 upload waits per frame, 9.26 ms (18.8 ms at 24 us a draw). `stage` and `fold`:
  zero upload waits and zero fallbacks (`stage_full`) in steady state, every family, 32.0
  copies stored per frame. `fold`: 32.0 folded and 0.0 flushed per frame (asserted:
  `folded + flushed == staged`, `flushed == 0`) and as many batches as `wait` (49, asserted
  `fold.batches <= wait.batches` and `fold.batches + staged <= stage.batches`); no credit wait.
- The fold does not depend on the per-copy owner cost: 36.85 ms at both 45 and 240 us, where
  `stage` loses 6 ms per frame at 240 us. Against `wait`: +24 % at 45 us (21.9 -> 27.1 fps
  on chip 7), +50 % at 24 us a draw.
- Ordering, chip 7 at 12/45: 544 draws (stage) and 544 (fold) issued before an update executed
  after the CPU had handed the new texels over and sampled the old ones; 4,053 and 4,053 draws
  after a copy sampled the new ones; no mismatch in any run. Negative control (`early`: direct
  store, no wait): 128 unordered stores, 7-8 draws sampled texels issued after them (the
  oracle fails it).
- The wait policy's modelled frame rate (18-22 fps) matches the trial's light-heavy seconds
  (17-22 fps).

### Kernel tests

- `savage3d_async.inc hllight_staged3d` (production `savage3d_mesa_stage_upload` and
  `savage3d_mesa_queue_prefixed` on the timed serial GPU, real `owner.c`; 16 and 32 bpp): a
  store queues nothing and reads no event; an unemitted slot never retires; the prefix in
  front of the reader's words is exactly wait, planemask, the copies (full rows and rest row),
  wait, then the reader and the fence; the ticket is the batch's; texels via the interpreter;
  ring fill, `-ENOSPC` uncounted, and the store's own poll/retire/retry (Low 4) wrapping to the
  base with two copies of the same page in order; unaligned and oversized counted
  (`unaligned`), invalid untouched; write-combined refusal falls back to stores, a failing
  window `-EIO` appends nothing; liveness `-EIO`; no retained claim = `skip`; the 16-copy
  prefix cap; a drop behind an emitted slot restores the head; 256 slots, page overlap, shape.
- `savage3d_owner_test.c` variant 100 (Part 2, review r1 finding 1; through `drm_dispatch`, the
  production owner, at all eight modes of variant 73): (1) an upload under a reader in flight
  does not wait and queues nothing, the ring holds the bytes, the per-second records are exact,
  and the next control's batch starts with the copy (prefix words checked word by word against
  `savage_stage_words`), the READ after it returns the new bytes; (2) aging: the reader passed,
  the copy not: a second upload is staged behind it, the heap unchanged; (3) an upload over a
  stale page (re-marked by a failed upload) and a page with a reader waits and zeroes the stale
  page's other bytes; (4) liveness `-EIO`: no wait, nothing queued; (5) an overlapping upload
  the copy cannot take (unaligned) sends the copy as its own batch, waits, then stores (5b: an
  aligned one goes behind it, two copies in one prefix); (6) no control, then a READ: the READ
  sends the copy first; (7) hold expiry sends it and keeps the claim; (10) a refused resume
  (generation change) at the flush drops it, nothing queued, the old texels stay; (8) close
  sends it, close records exact (`staged=10 staged_bytes=40960 full=0 skip=1 unaligned=1`,
  `folded=5 flushed=4 dropped=1`); (9, 32 bpp) the desktop's client has no ring and waits.
- `savage3d_owner_test.c` variant 100, Part 3 (review r2; `hllight100_part3`, a fresh client
  after cases 1-10 so their close records stay, at all eight modes): (11a, 6c prefix cap) a
  reader of T in flight, 17 uploads of 2 KiB into T: the first 16 neither wait nor queue; the
  17th sends the 16 as one fenced batch (head and 16 copies from consecutive ring slots, no
  closing wait, nothing else in it), still without a wait, and stays pending; per-second records
  `staged=17 staged_bytes=34816 folded=0 flushed=16 ring_live=17`, `stage_full=0`,
  `upload_waits=0`; (11b, 6a after 6c, ring full) distinct 4 KiB uploads into T stage behind the
  pending copy until the ring has no room (119 staged at a 512 KiB ring, 103 at 448 KiB): the
  owner sends the pending copies, its retry finds no room, and the upload waits; the wait reaches
  `drm_tail` (the flushed batch), the heap and a READ hold the last upload; (12, 6d) a staged
  upload under a reader, then `CIUKI_DRM_PRESENT`: the first batch after it is exactly head and
  copy (no closing wait), and T holds the new bytes once its ticket passes; (13, 6g) a staged
  upload, the engine quarantined (13a) or lost (13b) before the claim's hold expires: a READ gets
  `-EACCES` from `drm.c` (the backend is no longer qualified, nothing reaches the owner), the
  display worker's poll at the hold expiry sends the prefix and finds the engine gone: dropped,
  nothing queued, the service marked faulted; with engine and admission restored by the fixture
  a READ returns the bytes of 12 (the dropped copy never ran); close records exact
  (`staged=17+n+3`, `full=1`, `folded=0 flushed=17+n+1 dropped=2`, n the copies 11b staged).
- `mesa_texture_age.inc`: `mesa_drm_texture_written` ages exactly the range's pages, never
  lowers an age, refuses bad arguments.
- `savage3d_owner_test.c` variant 73: the heap answer is the rest less the ring and its guard,
  `[3d] mesa heaps ... stage_bytes=`.
- `mesa_perf_records_test.c` (`test_q3perf3`, the owner's extracted per-second records):
  `[3d] driver-stage pid= staged= staged_bytes= folded= flushed= ring_bytes= ring_live=` and
  `[3d] driver-stage-wait pid= stage_full= stage_skip= stage_unaligned=`, their reset every
  second and their worst-case lengths (all `UINT64_MAX`, below the 254-byte record).
- `test_testerlogs`: the five fx-hllight records survive the tester-log filter
  (`apps/hwreport/log_schema.inc` regenerated).

Revert checks (each fix reverted alone, its test run, the source restored and compared with
a copy; all 17 fail at the named place, 2026-12-22; Part 3's four, and M4b again on the Part 3 text, built from a mutated
copy of `savage3d_owner.c` beside the original and run as owner variant 100):

| # | Reverted | Fails at |
| --- | --- | --- |
| M1 | page aging at emission (`mesa_drm_texture_written` in `mesa_stage_emitted`) | owner case 2 |
| M2 | the stale-page check (`lazy_clean`) | owner case 3 |
| M3 | the prefix sent before a READ | owner case 6 |
| M4a/b | the overlap condition / the flush of an overlap that cannot be staged | owner `staged100` (case 5) |
| M5 | the flush at close | owner `staged100` (case 8) |
| M6 | the flush at hold expiry | owner case 7 |
| M7 | the prefix fed in front of the control | owner `staged100` (case 1) |
| M8 | no ring for the desktop's client | owner `open100` `stage_bytes` |
| M9 / M9b | the liveness check (owner / backend) | owner case 4 / `savage3d_async.inc` |
| M10 | the leading wait word (Low 5) | owner `staged100`; backend `savage3d_async.inc` |
| M11 | the closing wait word | owner case 1 |
| M12 | one poll/retire/retry inside the store (Low 4) | `savage3d_async.inc` |
| M13 | unemitted slots never retire | `savage3d_async.inc` |
| M14 | the drop of a refused flush | owner case 10 |
| M6c (Part 3) | the owner's flush and retry after `-ENOSPC` (`mesa_stage_upload`) | owner case 11a (`drm_done` moved: the 17th upload waited) |
| re-read (Part 3) | the ticket re-read after a staging attempt that did not store (the Part 2 text: re-read only after `mesa_transfer`'s own flush) | owner case 11b (the fallback's wait stops one batch short of the flushed copy, `drm_done != drm_tail`) |
| M6d (Part 3) | the flush before a presentation (`mesa_present_source`) | owner `staged100` called from case 12 (the first batch after the PRESENT is not the copy) |
| M6g (Part 3) | the drop for a lost or quarantined engine (`mesa_stage_flush` returns `-EIO` and keeps the copy) | owner case 13a (the READ after the restore sends and runs the copy: the new bytes instead of 12's) |
| M4b (Part 3 text) | the flush of an overlap that cannot be staged | owner `staged100` called from case 5 |

Not distinguishable by design (Part 3): removing the lost/quarantined condition from
`mesa_stage_flush` altogether (`M6g_path`) passes. The flush then reaches `mesa_queue`, whose
`mesa_qualified` check refuses a lost or quarantined engine (`-ENODEV`) before any word is fed,
and the error path drops the prefix the same way. The condition only saves that call.

Model (`mesa_hllight.inc`): `hl_upload` mirrors the Part 3 re-read (the ticket is read again
after a failed `hl_fold_stage`). The Half-Life workload never reaches that fallback
(`stage_full=0` in every run, asserted), so the model cannot catch its revert; owner case 11b
does.

Low 6 (the ticket read before `mesa_park`) has no host-observable revert: the host's engine
does not advance `drm_tail` between the feed and the park; it is kept for the target, where
another client's batch can be queued as soon as the claim is parked.

Decision 1 (ring accepted, review r1 finding 7): variant 73 keeps its assertion and counts the
ring as the client's texture memory. Mesa's card heap against the owner encoder's texture
budget (fx-savage16) at every variant-73 mode (fixture: 16 MiB VRAM; `HLLIGHT_BUDGET` lines of
variant 100):

| Mode | Mesa card heap | Ring | Encoder budget | Heap below budget by |
| --- | --- | --- | --- | --- |
| 320x240x16 | 15,589,376 | 524,288 | 15,941,632 | 352,256 |
| 512x384x16 | 14,639,104 | 524,288 | 14,749,696 | 110,592 |
| 800x600x16 | 12,214,272 | 524,288 | 11,784,192 | not below (430,080 above) |
| 960x720x16 | 10,674,176 | 524,288 | 9,797,632 | not below (876,544 above) |
| 1024x768x16 | 9,920,512 | 524,288 | 8,851,456 | not below (1,069,056 above) |
| 400x300x32 | 14,204,928 | 524,288 | 14,708,736 | 503,808 |
| 640x480x32 | 11,296,768 | 524,288 | 11,800,576 | 503,808 |
| 1024x768x32 | 3,694,592 | 458,752 | 4,132,864 | 438,272 |

Five modes fall below the old budget: 320x240x16, 512x384x16 and the three 32 bpp modes
(without the ring the 32 bpp heaps were 24,576 bytes above it). The trial's mode (1024x768x16)
keeps more than the budget.

## 3. B: submission cost

Code trace of one CMDBUF control (no hardware profile was available; the trial log's
`[3d] store-path`/`[3d] bciwc result=` records say whether the BCI stores were write-combined):

| Step | Where | Cost driver | Upstream |
| --- | --- | --- | --- |
| client trims, skips, walks STATE | `sdk/mesa/drivers/savage/savage.c` 99-150 | per control | no |
| lock word and `ctxOwner` cleared after every control | savage.c 151-163 (fx-q3mesa2) | next buffer re-emits the whole state and texture addresses | no (one client keeps its context) |
| transport, lease checks, process lookups | `render3d_transport.c`, `display_present.c` | per control | permission check only |
| staged user copies | `mesa_drm.c stage_copy` | per byte, per 4 KiB page pin | yes (Linux copies the buffer) |
| clip re-send, buffer checks | `mesa_drm.c buffer_checks`, `forget_scissor` | per buffer | checks no |
| target/texture revalidation after any STATE | `mesa_drm.c` 597, 624 -> `targets_valid` | per STATE x footprint pages | re-checks only texture addresses |
| owner queue: framing walk twice, resume/park (presenter mutex, cursor settle), deferred drain, event-register read, per-packet FIFO calls, fence | `savage3d.c mesa_queue`, `owner.c savage2d_drm_queue` 1884-1980 | per batch / per packet | one BCI page per flush, no fence |
| claim re-entry after the 20 ms hold (2D sync, `save_state`, `power_on`) | `savage3d.c` 3060-3070, `mesa_queue` | per lapsed claim | no |

Upstream comparison. Mesa's command buffer is `SAVAGE_CMDBUF_SIZE` 1024 qwords (savagecontext.h
87; the port keeps it). Linux without DMA runs `savage_fake_dma_flush` (savage_bci.c 523-556):
for each 1024-dword page one `BEGIN_BCI(used)` (a single `wait_fifo` for the whole page,
savage_drv.h 520-527) and then plain `BCI_WRITE` stores, no per-packet framing and no fence; an
event (`savage_bci_emit_event` 179-215) only where the client or a swap asks for one. The port's
owner walks the packets (`mesa_packet_size`), checks FIFO room per packet
(`fifo_send_budget`) and appends `BCI_WAIT_2D|BCI_WAIT_3D` plus an event to every batch
(owner.c 1941-1965): the fence and the per-packet room checks are what upstream does not do.
Both are the port's ticket and deferred-feed mechanism (fx-q3submit, fx-q3cpu), which the
verifier's reader tickets and this lane's ordering rely on, so they stay (decision 3).

Host figures (UBSan, this workstation, `HLSLOW` lines of `light_frames`): ~75-86 K words and
18-20 controls per 1,000-draw frame, `control_us` 148-169 per frame: ~8 us per control, ~2 ns
per word for the verifier alone (no MMIO). Unchanged by this lane (no control-path change);
the trial's ~180 us verify and ~240 us submit per menu control are target-machine costs that
the host cannot reproduce.

Changed in this lane: the staged store takes the retained claim once (one
`mesa_resume`/`mesa_park`), and with the fold (Part 2) the copy's words join the next control's
first submission under that submission's resume: no batch, fence, event or ring slot of their
own, so a light-heavy frame submits as many batches as before the lane (model: 49, against
Part 1's 81). Not changed (decisions, section 6): the
per-control `ctxOwner` reset (removing it safely needs a kernel signal that the claim was
released: an ABI addition), the per-STATE revalidation memo, the transport's repeated lease
checks, the per-batch fence.

## 4. C: the AGP heap reported full

At a client's first contended lock (the port clears the lock word after every control) Mesa's
`savageGetLock` runs `DRI_AGE_TEXTURES` on each heap; the zeroed SAREA region list makes
`driAgeTextures` reset the LRU with `driTexturesGone(heap, 0, heap->size, 0)`: one placeholder
object over the whole heap, no texture, not reserved. The card heap's placeholder goes at the
first allocation that does not fit (the duty-sorted eviction pass destroys placeholders); the
AGP heap's stays until the card heap is full, as on Linux. `texture_stats` counted every
allocated block as used, so the trial read `used=16777216 largest=0`. The AGP heap was usable
all along (the 2-3 MB used of the 8 MB card heap never needed it); the fx-gtamenu2 AGP budget
only affects the D3D reported memory. Fix (statistics only, no allocator change):
`cm_texture_stats.heap[].placeholder` counts evictable placeholders apart from `used`, and
`[3d] texture-heap ... placeholder=` prints it. Test (`agp_heap_frame`): before the first AGP
texture `used=0 largest=0 placeholder=16777216`; after it `used=1048576 largest=15728640
placeholder=0`.

## 5. What the next trial must show

Per second, in light-heavy scenes (the trial: 130-470 waits and 170-340 ms of blocked game
thread per second, 17-22 fps):

- `[3d] driver-upload`: `upload_waits` and `upload_wait_us` near zero.
- `[3d] driver-stage`: `staged` close to the uploads with a pending reader; `folded` close to
  `staged` (the copies ride the next control); `flushed` low (a READ, a presentation, the hold
  expiry or an overlap that could not be staged sent them alone); `ring_bytes=524288` on the
  8 MB heap, `ring_live` well below 256.
- `[3d] driver-stage-wait`: `stage_full`, `stage_skip` and `stage_unaligned` near zero; a
  non-zero value names the fallback that still waits.
- `[3d] queue ... ring_max=`: the owner ring's high-water mark (`drm_high_water`) below 64 in
  light-heavy seconds. A full ring blocks `savage2d_drm_queue` on its oldest ticket, a CPU wait
  that `upload_waits` does not count (review r1 finding 2); the fold adds no batch, so the ring
  use should not grow over upd14m's.
- `[3d] driver ... fence_poll_us=` (and `fifo_wait_us=`) in the same seconds: that wait shows
  here; it should not grow against upd14m's light-heavy seconds.
- `[3d] submit`/`[3d] control` cost per job, which fixes the per-copy owner cost the model
  brackets (10 us stored-copy work for the fold, 45-240 us per batch for Part 1's form).
- At exit: `[3d] mesa heaps ... stage_bytes=524288`, `[3d] mesa stage state=close` (`full`,
  `skip`, `unaligned` near zero) and `[3d] mesa stage-fold state=close` (`folded` close to
  `staged`, `dropped=0` on a healthy engine).
- `[3d] texture-heap heap=1 ... used=0 ... placeholder=16777216` while AGP is unused.
- Frames per second in the light-heavy maps against upd14m's 17-22 (model: about 27).

## 6. Decisions

1. **Ring size: accepted** (lead decision 2, review r1). Up to 512 KiB + a 4 KiB guard of each
   application client's Mesa card heap (1/8, 64 KiB granularity, only while the heap keeps
   `SAVAGE3D_TEXTURE_MIN`). Variant 73 keeps its assertion and counts the ring as the client's
   texture memory; the modes where Mesa's card heap falls below the old fx-savage16 encoder
   budget are listed in section 2 (Kernel tests): 320x240x16, 512x384x16 and the three 32 bpp
   modes.
2. **The fold: implemented** (Part 2, section 2): no copy batch of its own, no ABI change,
   patch 0021's pre-upload flush kept.
3. **Part B: unchanged.** No change without a T23 profile: the per-control `ctxOwner` reset
   (needs an abi.h claim-release epoch and an owner decision), the per-STATE revalidation memo
   and the transport's repeated lease checks (need the trial's `verify_us` against
   `submit_us`), the per-batch fence and per-packet FIFO room checks (kept: the ticket and
   deferred-feed mechanism this lane's ordering depends on).
4. **AGP destinations keep the reader wait** (not a 2D destination for the copy as written; the
   trial has no AGP-resident textures).
5. Counting (Part 2): an upload over stale (lazily zeroed) pages counts as `stage_skip`, not
   `stage_full`; `stage_full` means only that no ring room or slot was left after the prefix was
   sent and the ring was polled, retired and retried once. A full prefix (16 copies) is sent and
   the copy retried, not counted. A record larger than half the ring counts as
   `stage_unaligned` (a range the copy cannot take). A closing client without a retained claim
   drops its pending copies instead of entering a new claim (nothing reads its heap after it:
   the pages are zeroed before their next owner's first use).
