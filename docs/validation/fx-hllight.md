# fx-hllight: GPU-ordered Savage texture uploads, submission cost, AGP heap statistics

Directive: `docs/directives/fx-hllight.md` (trial upd14m, boot 206; T23, SuperSavage IX,
1024x768x16, agp=1). Base: `wt/hllows` at `1d1ded467`. Host evidence only (no QEMU, no image).

## 1. Sources

| Source | Version, pin | Used for |
| --- | --- | --- |
| Mesa `src/mesa/drivers/dri/savage/savagetex.c` | 7.11.2, [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2), SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` (vendored in `third_party/mesa-7.11.2`) | tile tables `tileInfo_pro` 67-73 and `tileInfo_s3d_s4` 82-88 (16-bit: 64x16 texel tiles of 2 KiB, 8x8 or 4x8 subtiles; 32-bit: 32x16); family choice 917-920 (`chipset <= S3_SAVAGE4` uses `tileInfo_s3d_s4`); `savageUploadTexLevel` 233; `savageMarkDirtyTiles` 409; `savageUploadTexImages` 999, and its wait before every dirty upload at 1039-1049 (`savageWaitEvent` on the heap timestamp with DRM 2.3, else `savageFlushCmdBufLocked` + `WAIT_IDLE_EMPTY_LOCKED`) |
| Mesa `savagestate.c` | 7.11.2 | `savageUpdateRegister_s4` 1355-1380 and `_s3d` 1382-1386: after an upload with an unchanged address the texture address is re-emitted "to flush texture caches" |
| Mesa `savageioctl.c` | 7.11.2 | `savageSwapBuffers` 440-474: one frame in flight (wait for the previous swap's event) |
| Mesa `src/mesa/drivers/dri/i915/intel_tex_subimage.c`, `intel_blit.c` | 7.11.2, same archive | the busy-texture pattern: `drm_intel_bo_busy(dst_bo)` at 91 selects a temporary buffer, `intelEmitCopyBlit` at 176 copies it into the texture inside the batch; `intelEmitCopyBlit` at `intel_blit.c` 90, ROP `GL_COPY` = `0xCC` at 51 |
| Mesa `src/mesa/drivers/dri/common/texmem.c` | 7.11.2 | `driTexturesGone` 374 (placeholder `CALLOC` + `mmAllocMem` at 399-414, `reserved` only when `in_use`); `driAgeTextures` 430-470 (reset at 461) ("Loop or uninitialized heap detected. Reset." -> `driTexturesGone(heap, 0, heap->size, 0)`); `driAllocateTexture` 494-625 (no-eviction pass over every heap, then the duty-sorted eviction pass that destroys placeholders: "If this is a placeholder, there's no need to keep it") |
| Linux savage DRM `savage_bci.c`, `savage_state.c` | v6.1.100 (`third_party/linux-savage-drm`, `UPSTREAM.json`) | `savage_bci_emit_event` 179-215 (`BCI_CMD_WAIT_2D`/`_3D` before the event); `savage_dispatch_clear` 835, `savage_dispatch_swap` 916 (the 2D sequences the port already emits; swap as the EXA copy, PATCHES.md item 5) |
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
  the engine's done ticket and none of its pages waits for lazy zeroing (`lazy_clean`), it calls
  `savage3d_mesa_stage_upload`: retire slots whose copy ticket passed, reserve contiguous room
  (2 KiB units, at most 64 live copies, a record at most half the ring), build and check the
  copy words (source inside the ring, destination inside the client's card texture heap, no
  overlap, 16-byte aligned offsets, dword multiple, 16/32 bpp, at most one 256 KiB record),
  check the owner's framing (`savage2d_drm_validate_chip`), resume the retained claim, check
  device liveness (`0x48c40` all-ones -> `-EIO`), store the bytes through the write-combined
  alias (`write_block`, 64 KiB windows) or the uncached word stores, queue the copy as one
  fenced batch under the same claim, park. The pages then age to the copy's ticket
  (`mesa_drm_texture_written`), so a later direct CPU write of them waits for the copy.
- Words of one staged copy (20 + fence): `0x960100d7, ~0` (plane mask), then for the full
  2048-byte rows and for the rest row: `0x960400e2, dst, BD, src, BD` (E2/E3 PBD, E4/E5 SBD;
  the port's one-packet form of EXA's two `BCI_SET_REGISTER` packets, as the SWAP port,
  owner.c `mesa_packet_size`), `0x4bcc0900` (`RECT | XP | YP | ROP 0xCC | DEST_PBD |
  SRC_SBD_COLOR`), `0`, `0`, `H << 16 | W`; `BD = 0x10000000 | bpp << 16 | 2048 / pixel`
  (linear, `TILE_NONE`). The owner appends its fence `0xc0030000` (wait 2D and 3D) and event.
- Ordering: every batch ends with wait-2D-and-3D and its event (owner.c `savage2d_drm_queue`),
  so the copy starts after the reader batches finish and completes before the next batch's
  draws; Mesa re-emits the texture address after every upload (savagestate.c 1355-1386), which
  flushes the texture cache in the client's next command buffer. Copies of one client run in
  ticket order through the FIFO ring, so two staged updates of the same page land in order.
- Fallback (unchanged reader-ticket wait): no ring, no retained claim, ring or slots full, a
  record larger than half the ring, an unaligned range, stale (lazily zeroed) pages, the AGP
  heap (not a 2D destination). No pending reader: the direct store, as before.
- Families: the 2D copy moves bytes; Mesa has already laid the texels out in the family's tile
  layout (`tileInfo_pro` or `tileInfo_s3d_s4`), so every family the port supports (Savage3D,
  MX/IX, Savage4, ProSavage/Twister/ProSavageDDR, SuperSavage) takes the same words; the
  smallest upload unit is a 64-byte subtile, so Mesa's ranges are always 16-byte aligned.
  The model below runs all seven chip tags.

### Upstream deviation (recorded in `third_party/mesa-7.11.2/CORE-PATCHES.md`)

No Mesa unit changed: Mesa still calls the port's upload (`cm_texture_update`) exactly where
patch 0021 does. The deviation is in what the CiukiOS kernel does with it: upstream waits for
the engine before the CPU writes a dirty texture, CiukiOS queues the bytes behind the readers.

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

Results (all seven chip tags, steady state = frames 2-7; chip 7 shown):

| gpu_draw | stage_us | wait policy: waits/frame, wait ms/frame, frame ms (fps) | stage policy: waits, copies/frame, frame ms (fps) |
| --- | --- | --- | --- |
| 12 us | 45 us | 32.0, 9.26, 45.74 (21.9) | 0, 32.0, 37.92 (26.4) |
| 24 us | 45 us | 32.0, 18.81, 55.29 (18.1) | 0, 32.0, 37.92 (26.4) |
| 12 us | 240 us | 32.0, 9.26, 45.74 (21.9) | 0, 32.0, 44.16 (22.6) |

- Zero upload waits and zero ring-full fallbacks in steady state, every family; no credit
  wait: 81 batches per frame (49 + 32 copies) stay inside the 64-batch ring's progress.
- Ordering: 544 draws issued before an update executed after the CPU had handed the new texels
  over and sampled the old ones; 4,053 draws after a staged copy sampled the new ones; no
  mismatch. Negative control (`early`: direct store, no wait): 128 unordered stores, 7-8 draws
  sampled texels issued after them (the oracle fails it).
- The wait policy's modelled frame rate (18-22 fps) matches the trial's light-heavy seconds
  (17-22 fps); the gain depends on the per-copy owner cost: about +20 % at 45 us, +3 % at 240 us.

### Kernel tests

- `savage3d_async.inc hllight_staged3d` (production `savage3d_mesa_stage_upload` on the timed
  serial GPU, real `owner.c`): copy queued behind the reader with no event read, exact words,
  texels via the interpreter, write-combined block and uncached stores, `-EOPNOTSUPP` window
  falls back to stores, `-EIO` window reported with nothing queued, ring fill/full/retire and
  wrap, oversized/unaligned/out-of-range/invalid untouched, liveness `-EIO`, no retained claim
  `-EAGAIN`; 16 and 32 bpp.
- `mesa_texture_age.inc`: `mesa_drm_texture_written` ages exactly the range's pages, never
  lowers an age, refuses bad arguments.
- `savage3d_owner_test.c` variant 73: the heap answer is the rest less the ring and its guard,
  `[3d] mesa heaps ... stage_bytes=`.
- `mesa_perf_records_test.c` (`test_q3perf3`, the owner's extracted per-second records):
  `[3d] driver-stage pid= staged= staged_bytes= stage_full= ring_bytes= ring_live=`, its reset
  every second and its worst-case length (below the 254-byte record).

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

Changed in this lane: the staged copy takes the retained claim once (stores and queue under one
`mesa_resume`/`mesa_park`, `mesa_feed`), not twice. Not changed (decisions, section 6): the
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

- `[3d] driver-upload` in light-heavy scenes: `upload_waits` near zero (only ring-full or
  stale-page fallbacks), `upload_wait_us` near zero; `[3d] driver-stage`: `staged` close to the
  uploads with a pending reader, `stage_full` near zero, `ring_bytes=524288` on the 8 MB heap.
- `[3d] mesa heaps ... stage_bytes=524288`; `[3d] mesa stage state=close` at exit.
- `[3d] texture-heap heap=1 ... used=0 ... placeholder=16777216` while AGP is unused.
- Frames per second per second in the light-heavy maps, against the 17-22 of upd14m, and the
  `[3d] submit`/`[3d] control` cost per job, which decides how much of the wait time is gained.

## 6. Decisions for the lead

1. The ring takes up to 512 KiB + 4 KiB of the Mesa card heap (1/8, 64 KiB granularity): at
   16 bpp 512x384 the host fixture's heap falls 110 KiB below the old encoder budget that
   variant 73 compared with; the test now counts the ring as the client's texture memory.
2. One fenced batch per staged copy (32 extra batches per frame in the model). Folding pending
   copies into the client's next command buffer would save the per-batch owner cost but needs
   a ticket for a batch not yet queued and a 2D-to-3D wait inside one batch.
3. Part B items that need either an ABI addition (claim-release epoch to stop the per-control
   `ctxOwner` reset) or a target-machine profile (owner fixed cost per batch) before changing.
