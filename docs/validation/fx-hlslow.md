# Savage texture uploads during drawing

The [directive](../directives/fx-hlslow.md) asks whether lightmap traffic can
reproduce the short low-rate interval. The trial totals do not identify the
GL calls or their offsets. The host fixture is synthetic: 1,000 ten-vertex
surfaces, 19 interleaved 16x16 updates to 128x128 lightmap pages, 16-bit
textures at 1024x768. It tests different pages and repeated writes to one
in-flight page, on chip 2 (Savage/MX/IX) and chip 7 (the T23 SuperSavage IX).
No commercial data, GPU or physical frame-rate measurement is involved.

## Primary-source check and decision

- [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2):
  the local archive's SHA-256 matches `UPSTREAM.json`:
  `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
  Original `savagetex.c`, `savageioctl.c` and `savagestate.c` were extracted
  individually and match their source pins. `savageMarkDirtyTiles` marks
  **2 KiB tiles**, assembled from subtiles by `savageUploadTile`. Consumed
  vectors were never cleared. Also, the tile-count multiplication/division
  lacked parentheses and the mip loop counted the preceding image's tiles.
  Clearing bits requires correcting both counts. Transport contiguous dirty
  complete tiles; keep whole-object transport for fresh storage, compressed,
  tiny and incomplete layouts. Changes are enumerated in
  [CORE-PATCHES.md, section 0021](../../third_party/mesa-7.11.2/CORE-PATCHES.md#0021-savage-dirty-texture-upload-fx-hlslow).
- The loader advertises DRM 2.2, keeping ELTS without 2.3's event and flush
  on every bind. Its old upload branch flushes, emits WAIT_2D+3D and waits.
  Upstream 2.3's `savageTimestampTextures`, `savageTexImageChanged` and
  `common/texmem.c` instead age heap reuse. Preserve ordering, using the
  existing physical command-buffer tickets and verified texture footprints
  rather than emitting another logical event. Mesa submits buffered readers
  before a resident write if its saved or subsequent state names that
  allocation. A fresh allocation always submits: its storage may partially
  overlap an evicted object's range. Cache-invalidating texture-address
  re-emission in `savagestate.c` is unchanged.
- [Linux v6.1.100 Savage DRM](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100):
  downloaded originals of `savage_state.c`, `savage_bci.c` and `savage_drv.c`
  from the stable maintainer's [mirror](https://github.com/gregkh/linux/tree/v6.1.100/drivers/gpu/drm/savage)
  match the original hashes in `UPSTREAM.json`/`SHA256SUMS`. The port guards
  and hooks in the vendored copies are already documented separately.
  `savage_bci_cmdbuf` sends accepted prefixes on rejection;
  `savage_fake_dma_flush` uses FIFO credits, and the completion event puts
  WAIT before its tag. Ciuki's existing physical tail covers both engines,
  including deferred words. Age complete validated footprints at the final
  tail, even on a rejected prefix, and wait for the newest overlapping age.
- `savage_driver_firstopen` in Linux's `savage_bci.c` maps the framebuffer
  with `_DRM_WRITE_COMBINING`. Keep the bounded WC heap alias, write drain,
  uncached fallback and AGP writeback. Linux's
  [device I/O](https://docs.kernel.org/driver-api/device-io.html) documents
  posted-write completion; [x86 PAT](https://docs.kernel.org/arch/x86/pat.html)
  describes mapping attributes and alias restrictions. No memory type,
  aperture, heap limit or alias policy changes here. The owner's Windows 98
  Resource Kit, chapter 30, `wrk c30_3` (`wrkc30_3.htm`, “Supporting
  Accelerated Graphics Port”), also describes GART texture heaps and the
  UC/WC distinction; its private text is not copied into the repository.
- [Quake gl_rsurf.c](https://github.com/id-Software/Quake/blob/master/WinQuake/gl_rsurf.c)
  supplies the public example of animated styles and lightmap subimages.
  The fixture follows the repository's `mesa_hlgl.inc` geometry style; this
  does not establish GoldSrc's actual call sequence in c1a2.

## Implementation and safety boundary

The verifier stores one 64-bit last-reader ticket per 4 KiB card/AGP heap
page and an index list for pages touched by the current ioctl. It records
only bounded footprints of enabled textures under the existing checks,
including inherited state, both units and every sampled mip. The ioctl's
final ticket covers continued fake DMA and accepted prefixes. Failed
transports refuse later upload proofs. New/unread storage has ticket zero.
Tracking costs 12 bytes per heap page (30 KiB for the fixture's 10 MiB heap);
allocation failure is the existing recoverable creation failure.

Card uploads wait before lazy zeroing and copy under the retained claim,
parking it again afterwards. The WC block path, its drain, 64 KiB service
cadence and UC fallback are retained. AGP writes wait for their own checked
reader age, then use the existing bounded writeback. CPU reads, plane
accesses, guard checks and teardown retain their full synchronization.
No public ABI or SDK header changed; no new panic path or verifier exemption.

`CIUKI_MESA_PATCHED_ROOT` optionally places generated views in a writable
worktree cache when shared `build/external` is read-only. Source hashes and
patch application remain the same for all profiles.

## Before/after workload

Baseline includes the inherited synthetic fixture but precedes the upload
fix. A frame without texture changes has 17 submissions on either chip.
For different lightmap pages, the measured deterministic counts are:

| Per frame, 1,000 surfaces / 19 updates | Before | After, chip 2 | After, chip 7 |
| --- | ---: | ---: | ---: |
| Uploaded bytes | 622,592 | 38,912 | 38,912 |
| Upload jobs | 19 | 19 | 19 |
| Mesa idle events | 19 | 0 | 0 |
| Mesa event waits, including swap pacing | 20 | 1 | 1 |
| Fenced submissions | 36 | 17 | 18 |
| Verifier PIO chunks | 42 / 36 | 32 | 32 |
| Verified emitted words | 86,317 / 75,209 | 85,633 | 74,615 |
| Controls | 76 | 19 | 20 |
| Upload waits reaching the current tail | 19 global idle waits | 0 | 0 |

Before, each update also reached the kernel's full transfer barrier: 19 Mesa
idle waits plus 19 kernel drains explains the **class** of 38 drains/frame
in the trial hypothesis. The host reproduces that mechanism, not the trial's
exact 75 submissions or a measured 9–12 fps.

The frozen-completion mock may perform several old-prefix retirements for
different pages; those waits end before current unrelated work. A repeated
write to the same live page still retires its last reader before overwrite.
The fixture preserves that required dependency, instead of claiming every
upload can run without waiting. Its costs are reported separately.

Expected residual on the T23's two-unit chip: **chip 7, frame 3**, repeated
updates to the same page while its earlier reads are in flight. These are
host counts, with frozen completion; an upload can retire an old prefix
without reaching the current tail.

| Chip 7 frame 3 (same page in flight), per frame | Before | After |
| --- | ---: | ---: |
| Uploaded bytes / records | 622,592 / 19 | 38,912 / 19 |
| Mesa idle events / event waits including pacing | 19 / 20 | 0 / 1 |
| Fenced submissions / PIO chunks | 36 / 36 | 36 / 36 |
| Controls | 76 | 38 |
| Necessary upload prefix waits | global drains | 19 |
| Of those, waits reaching the current tail | global drains | 4 |

This residual may dominate a multitexture lightmap renderer. Removing the
second full barrier, the release/save/re-entry and 15/16 of the copied bytes
is established; removing every upload wait or reaching 30 fps is not.

At an explicitly assumed 100 MiB/s copy bandwidth, the byte-copy component
is **5.9375 ms -> 0.3711 ms** per frame, a saving of 5.5664 ms. This model
excludes GPU execution, synchronization latency and scheduling. More
completely, the old path adds 19 Mesa idle barriers + 19 kernel drains +
622,592/B; the new path adds the necessary last-reader prefix waits +
38,912/B. Host thread CPU samples are reported without extrapolating them
to the Pentium III.

CONTROL/CONTROL_REF execute in the caller; uploads execute on the display
worker (`core/render3d_transport.c`). The synthetic callback counts jobs and
CPU copy time, but cannot measure physical display-worker wait time. The
worker no longer has the per-upload full engine barrier. Real c1a2 timing
and removal of the startup interval require lead/hardware evidence.

## Validation

`tests/host/mesa_hlslow.inc` checks every card texel with an independent
16-bit tiling decoder for sparse updates, crossing rectangles, bit 31 reuse,
contiguous and disjoint dirty runs, and unchanged texels. It also checks a
non-base mip, tiny layouts and repeated DXT1 updates on the chip advertising
EXT_s3tc. `mesa_texture_age.inc` covers card/AGP, both units, full mip
footprints, untouched storage, inherited state, rejected prefixes and ranges
crossing page boundaries. `savage3d_async.inc` checks the production transfer
against a delayed-event engine: no observation for unread storage, retirement
of only the named prefix, later work retained, invalid no-write and full
barrier restoration. Existing owner tests cover WC/UC and AGP paths.

The exact verification commands, outcomes and sandbox exclusions are in
`build/codex/hlslow-report.md`. LeakSanitizer and i386/H1 execution remain for
the lead. No QEMU, systemd scope or image build was run by this lane.

## Round 2 integration, ordering and trial evidence

Patch 0021 applies after 0018 with `--fuzz=0`; its input and 0018/0019
stay unchanged. The source-list test checks the AST dictionary keys before
Python can silently discard a duplicate. The generated-view override must
remain under the worktree root so object naming is defined.

Residency is sampled after the first `LOCK_HARDWARE` has aged the heaps.
[Mesa's common texture manager](https://raw.githubusercontent.com/notaz/mesa/mesa-7.11.2/src/mesa/drivers/dri/common/texmem.c)
`driAgeTextures` calls `driTexturesGone`, swapping out overlapping objects;
`savageGetLock` invokes it. A second-lock loss returns with dirty bits intact.
The 96 KiB eviction fixtures use legal 64-square RGBA8 textures (six 16 KiB
allocations; the conservative full-chain/two-unit limit rejects 128-square
textures in this heap). Both chips submit the CMDBUF containing A's draw
before B overwrites its range; B's reader ticket equals that buffer's ticket.
Two contexts on one display additionally exercise heap aging. B allocates on
a second GL thread and is joined before A resumes; Mesa's TLS transition is
primed first, so MakeCurrent cannot hide the case with an implicit flush.
A still has a stale resident object and buffered draws before its next lock;
its CMDBUF precedes the re-upload. No verifier check or GL limit is relaxed.

Every card texture transfer again reads `0x48c40` for device liveness.
All-ones returns `-EIO` without copying: a retained claim is parked, an
ordinary claim is left. The saved value is used only for plane transfers.
The Linux [device I/O rules](https://docs.kernel.org/driver-api/device-io.html)
and [Savage DRM source](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/gpu/drm/savage/savage_bci.c)
were rechecked; WC drains, cache attributes and fake-DMA completion stay as
before. The owner's read-only Resource Kit chapter 30 AGP section was also
rechecked; no heap or memory limit changes.

Per-second driver records now include a bounded `driver-upload` continuation:

- `upload_waits`: verified upload ticket newer than `engine->drm_done` at
  query time, for card or AGP; `upload_tail_waits`: those pending tickets
  equal to `engine->drm_tail` at that same snapshot. No status read is added.
- `upload_wait_us`: wall time of those pending waits, including errors;
  nested in `transfer_us` and the engine's existing `fence_poll_us`/`poll_us`.
- `texture_upload_bytes` / `texture_uploads`: successful card and AGP texture
  bytes / records, excluding plane transfers and failed writes.

The same driver's report also snapshots transport records `calls`,
`calls-more` and `worker`. They count every `CIUKI_DRM_*` syscall kind after
wire validation, including later refused calls; QUERY through BUFFERS have
separate numeric fields. A bounded 16-PID recent-activity table prevents
background desktop/capability requests from erasing the game's counts.
The first window may include capability/open requests preceding client open.
Completed upload/present dispatch wall times in the display worker are
`worker_upload_us` and `worker_present_us`, excluding caller-thread controls,
queue/wake/resume time and between-job polling. They include nested waits and
yields, not CPU utilization. A dispatch crossing a report boundary belongs
to the window in which it completes. Without a calibrated TSC only call
counts are emitted. All records fit the logger; regenerated collector schema
and filter tests preserve the added numeric evidence.

Trial acceptance for c1a2's first seconds requires FPS **and** these upload
wait/byte/record/syscall/worker counters with `poll_us` (per-second
`fence_poll_us`). Record the same evidence for GTA III's per-frame uploads.
The 30 fps startup target remains a hardware gate, not a host result.

The RGB565 mode matrix also exposed a pre-existing D3D7 **host fixture**
assumption: `scene.c` requested a fixed 320x240 mode/depth surface even when
`--mode` had selected a larger color target. Wine 9's original
[`wined3d_device_validate_device`](https://raw.githubusercontent.com/wine-mirror/wine/wine-9.0/dlls/wined3d/device.c)
checks the attached depth view against the color view and refuses a smaller
one with `D3DERR_CONFLICTINGRENDERSTATE`; the current port has the same check.
Use the selected mode in the fixture's display request, and the actual
render-target description for its depth surface and viewport. Preserve all
validation assertions and the windowed client dimensions; change no Wine,
Mesa or kernel validation behavior. The default 320x240 case remains the
same. Rerun the matrix with the rebuilt fixture.

## Telemetry scope (lead, at integration)

The `calls`, `calls-more` and `worker` records are per process: `w32_render3d_drm_report` keeps one window per PID,
and the first Savage DRM client of that process that reports in a window carries the whole window. A second client of
the same process (Wine with an extra swapchain or device) reports zeros for those fields in that window.
