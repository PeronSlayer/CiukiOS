# fx-q3dm17: Quake III CPU cost on q3dm17 with many bots (driver submission path)

Directive `docs/directives/fx-q3dm17.md` (2026-12-07). Worktree `wt/q3dm17` from `42ea8bde8` (upd13q, installed as
boot 147). Written 2026-12-07.

Evidence read: the trial machine's network log of boot 147 (private, read in place, never copied here; the figures
below are aggregates of its per-second `[3d]` and `[gl]` records of pid 35), the kernel symbol map, `SAVAGE.dbg` and
the opengl32 PE map of the installed build. Every figure under "after" is an estimate for the T23, not a
measurement. Nothing here was run in QEMU or on hardware.

## 1. Sources

- **Linux savage DRM, v6.1.100** (vendored as `third_party/linux-savage-drm`,
  <https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100>):
  - `savage_drv.h:556` `DMA_COPY(src, n)` is `memcpy(dma_ptr, (src), (n)*4)`.
  - `savage_state.c:540, 810, 820`: `savage_dispatch_vb_prim` (reordered case) and `savage_dispatch_vb_idx` copy
    one vertex per index with `DMA_COPY`.
  - `savage_state.c:549`: only the non-indexed, unreordered case with `vb_stride == vtx_size` copies a run of
    vertices in one call.
  - `savage_drv.h:85` and `savage_bci.c:805`: faked DMA of `SAVAGE_FAKE_DMA_SIZE` (4 pages of 1024 dwords), flushed
    word by word to the BCI by `savage_fake_dma_flush`.
- **xf86-video-savage 2.3.9** `src/savage_driver.c:1598-1603` (vendored,
  <https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9/src>): "DMA is not
  supported on SuperSavages." X.Org forces `CommandDMA = VertexDMA = FALSE` on `S3_SUPERSAVAGE`. On this chip the
  Linux DRM therefore runs with faked DMA, as CiukiOS does.
- **Mesa 7.11.2** `src/mesa/drivers/dri/savage` (vendored as `third_party/mesa-7.11.2`,
  <https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri/savage>):
  - `savage_xmesa.c:85-87`: the defaults are `enable_vdma` true, `enable_fastpath` true and `sync_frames` false.
  - `savage_xmesa.c:506-509`: `if (!savageScreen->bufs || savageScreen->chipset == S3_SUPERSAVAGE)
    imesa->enable_vdma = GL_FALSE;`, so Mesa itself turns vertex DMA off on SuperSavage.
  - `savagetris.c:1052, 1189`: the vertex-DMA paths are reached only with `enable_vdma`.
- **Linux TSC conversion, v6.1.100**:
  - `arch/x86/kernel/tsc.c` `cycles_2_ns()`: `ns += mul_u64_u32_shr(cyc, data.cyc2ns_mul, data.cyc2ns_shift)`
    (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/arch/x86/kernel/tsc.c?h=v6.1.100>).
  - `kernel/time/clocksource.c` `clocks_calc_mult_shift()`: the largest shift whose rounded
    `((u64)to << sft + from / 2) / from` fits 32 bits
    (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/kernel/time/clocksource.c?h=v6.1.100>).
  - `include/linux/math64.h` `mul_u64_u32_shr()`: the 96-bit product of the high and low words
    (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/include/linux/math64.h?h=v6.1.100>).
- **Linux i386 `__memcpy`**, `arch/x86/include/asm/string_32.h` v6.1.100: `rep ; movsl`, then
  `andl $3,%ecx; jz 1f; rep ; movsb`. The byte tail runs only when `n & 3` is not zero
  (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/arch/x86/include/asm/string_32.h?h=v6.1.100>).
- **f0-42 contract R1** (`docs/design/win98-class-resource-management.md`) allows at most 1 ms between safe
  points. The bulk safe point is set in `docs/validation/fx-q3cpu2.md`, and the write-combining store and its
  per-line fence in `docs/validation/fx-bciwc.md`.

## 2. Per-frame split, boot 147 (pid 35, Quake III 1.32c, 1024x768x16, BCI WC on)

Segment A is the first map: 515 one-second records, 26,055 frames, 50.6 fps, GPU-bound (`fence_poll_us`
12.75 ms a frame). Segment B is q3dm17 with more bots: 97 records from `start_us` 1654000000, 1,962 frames,
20.2 fps, CPU-bound. The profile samples are 1 ms each. Regions are from `[3d] prof-regions`; pages are from
`[3d] prof`, whose top lists are truncated, so page figures are lower bounds for their page.

| Component (ms per frame) | A | B | B after (estimate) |
| --- | ---: | ---: | ---: |
| quake3.exe 1.32c (region 004, stripped: engine, botlib, renderer front end) | 0.95 | 8.89 | 8.89 |
| Game code outside the image (regions 667, 6a7/6a8, 6cf/6d0: compiled QVM / heap) | 0.34 | 4.00 | 4.00 |
| opengl32.dll, regions 710-717 (Mesa core TNL, savage DRI, WGL front end) | 0.59 | 8.31 | 8.31 |
| System DLLs (ntdll 700, user32 704, wsock32 718, 702/705/749) and the 7ffe gate page | 0.58 | 2.67 | 2.67 |
| SAVAGE.CKM (region c10) | 1.06 | 10.01 | 9.8-9.9 |
| of which `hw_write_bci_wc` (page c100c000) | 0.69 | 6.72 | 6.6-6.7 |
| of which `ciuki_savage_draw` (page c103f000) | 0.08 | 1.20 | 1.20 |
| Other kernel (regions c02-c06) | 1.91 | 7.52 | 6.2-7.1 |
| of which `memcpy` (page c0583000) | 0.21 | 2.31 | 1.7-2.0 |
| of which `udivmod64` page (c0581000, shared with the entropy pool) | 0.10 | 0.57 | 0.0-0.47 |
| of which timing pages c03b1000-c03b3fff (`ktime_tsc_per_ms`/`ktime_cycles`, ktimer, kmutex) | 0.54 | 0.79 | 0.6-0.7 |
| pid 35 total (`calls` kernel_ms + user_ms) | 5.6 | 42.7 | 41.2-42.1 |
| Desktop task (`cpu.desktop_us`) / display worker (`cpu.display_us`) | 0.44 / 0.29 | 1.78 / 0.36 | same |
| Frame (1000 / fps) | 19.8 | 49.4 | 47.9-48.8 (20.5-20.9 fps) |

The cost grows with the scene in these places (per frame, A to B):

- BCI words: 13k to 171k (`store` direct + queue + wait words).
- Client submissions: 2.7 to 29.7 (`[gl] second`); controls: 6.7 to 31.8.
- Vertex upload: 109 KB to 668 KB.
- `control submit_us` from 0.94 to 10.64 ms and `verify_us` from 0.37 to 4.40 ms.

The store rate is the same on both maps: 51.6 ns a word on A, 43.7 (direct) and 45.0 (queued) ns a word on B. It
is bus-bound by the per-line fence design of fx-bciwc, not by our code around it.

Grouped by owner, B is:

- game: 12.9 ms (quake3.exe plus game code);
- Mesa and WGL: 8.3 ms;
- our module plus kernel: 17.5 ms (store 6.7, kernel copies 2.3, the verifier's checks 1.2, the rest spread
  across many pages);
- system DLLs: 2.7 ms;
- desktop: 1.8 ms.

The top-10 truncation of the per-record lists hides the tail of every group.

## 3. Our costs named and cut

1. **The owner's microsecond clock divided three times per reading.**
   - Before, `src/kernel/drivers/video/s3savage/owner.c` `hw_now` computed
     `cycles / per_ms * 1000 + cycles % per_ms * 1000 / per_ms`: two `__udivdi3`, one `__umoddi3` and three
     `ktime_tsc_per_ms()` calls.
   - The transport reads this clock per job, per FIFO chunk and per credit wait. The production transport in
     `tests/host/savage_submit_defer_test.c` counts 10.9-12.7 readings per 1000 BCI words and 30-35 per flush,
     which is 1,900-2,200 readings and about 6,000 helper calls a frame at B's 171k words.
   - Fix: `owner.c:2761-2788` converts with a multiplier and shift computed once from the boot calibration (new
     `src/kernel/include/ciuki/tsc_scale.h`, Linux `cycles_2_ns`/`clocks_calc_mult_shift`). That leaves one
     calibration read and no division per reading. The shift search starts at 53 instead of Linux's 32 so the
     multiplier keeps 32 significant bits (header comment).
   - Error against the exact formula: at most 1 µs plus 2^-32 of the value, so a duration is off by at most
     2 µs plus 2^-32 of itself. The result never decreases. The calibration is written once at boot
     (`core/timing.c` `timing_calibrate`). The exact division is kept for a TSC under 1 MHz or above 2 THz.
2. **The write-combining store offered the bulk safe point every 32 words.**
   - Each point is two kernel clock calls (`ktime_tsc_per_ms`, `ktime_cycles`/RDTSC), and the 32-word interval
     was set for the uncached loop (under 0.5 µs a store).
   - The lined store runs at 44-52 ns a word, so 171k words were about 5,300 points and 10,700 clock calls a
     frame. Line c03b1e00 (`ktime_tsc_per_ms` tail and `ktime_cycles`) alone shows 0.23 ms a frame in B.
   - Fix: `src/kernel/include/ciuki/hw_delay.h:63-75` adds `HW_POLL_BULK_WC_WORDS 256`, used at
     `owner.c:2998-3008`.
   - The point is still taken between whole lines only, and R1's elapsed rule is unchanged. Lateness is 256 lined
     stores: 11-13 µs at the measured rate and 102 µs at the owner's "stalled" rate of 400 ns a word. That is
     inside the 16 µs class of the uncached loop at the measured rate and far inside R1's half millisecond.
     Upstream's `savage_fake_dma_flush` has no point between the stores of a page.
3. **Three string instructions for every dword-aligned, dword-sized copy.**
   - Before, `src/kernel/lib/string.c` `copy_up` and `memset` always ran the head and tail `rep movsb`/`rep stosb`,
     even with a zero count.
   - The verifier's `DMA_COPY` copies each indexed vertex separately (40 bytes, about 17k a frame in B), and a REP
     with ECX = 0 still pays its microcode start.
   - Fix: `string.c:39-48` and `string.c:105-108` skip zero-count heads and tails, as Linux `__memcpy` does. A
     dword-aligned copy is now one `rep movsl`. Same bytes, same order, DF clear.

No change touches Mesa or the Linux DRM sources, `abi.h` or a public SDK header.

## 4. Mesa share and upstream options (report only)

- opengl32 takes 8.31 ms of the 49.4 ms frame on B (17 %). The top lines are:
  - `_tnl_draw_prims`;
  - the x86 assembler transform (`.LK_GTPGR_top`) and clip test (`_mesa_x86_cliptest_points4`);
  - `savage_render_triangles_elts` / `savage_render_poly_elts`;
  - `run_texnorm_stage`;
  - `vbo_get_minmax_index`;
  - `savage_command`.
- Mesa's x86 assembler paths are already in use.
- Every upstream lever is at Linux's default for this chip:
  - `enable_fastpath` on;
  - `sync_frames` off;
  - vertex DMA off on SuperSavage, both in Mesa (`savage_xmesa.c:506`) and in X.Org (`savage_driver.c:1601`);
  - command DMA off on SuperSavage (X.Org).
- Linux on a SuperSavage therefore uses the same faked-DMA path through `savage_dispatch_vb_idx` as CiukiOS. No
  change is proposed.
- The game's own code (quake3.exe plus the compiled game code, 12.9 ms) grows with the bot count and is outside
  this lane.

## 5. Proposals that need the owner (not applied)

- **P1, Linux DRM:** in `savage_dispatch_vb_idx` (`savage_state.c:818-821`), copy runs of consecutive indices
  with one `DMA_COPY` when `vb_stride == vtx_size`, as `savage_dispatch_vb_prim` already does for whole ranges
  (`savage_state.c:549`). The benefit depends on Quake III's run lengths, which no recorded trace shows: indexed
  triangle lists from strips and fans give runs of 2-3. A Mesa-to-DRM index trace should come first. This would
  be an upstream modification (`docs/validation/fx-mesasavage.md` inventory).
- **P2, WC fence floor:** the store costs 6.7 ms of 49.4 ms at 44-52 ns a word on both maps. That rate is the
  fx-bciwc owner design (one line at a time, a fence per line, interrupts off per line). Any change to the
  per-line fence is a revision of that decision and of its ordering argument, not a tuning.

## 6. Host evidence

Commands, exit codes and logs are in `build/codex/q3dm17-report.md`. Cost lines:

- `COST fx-q3dm17 string_ops_per_aligned_vertex_copy (32..64 bytes) before=3 after=1 misaligned_dst_40=3
  dword_size_dst_aligned=1`. The host i386 bench gives 10.1-10.2 ns before and 5.0 ns after for a 36- or 40-byte
  aligned copy (user mode, not a Pentium III).
- `SCALE fx-q3dm17 per_ms=1130000 mult=3892076558 shift=42`: one hour of uptime is off by 1 µs, and the largest
  error in the first day for calibrations from 100 MHz is 18 µs. The test checks 17 calibrations over the whole
  64-bit range, monotonicity, and the old formula as the reference.
- `SAVAGE_CLOCK_READS case=overlap ... per_1000_words_x10=127 per_flush_x10=350
  udiv_helper_calls_per_frame_before=2316 after=0` (60k-word model frame).
- `COST fx-q3dm17 wc_safe_points_per_1024_words before=32 after=4 clock_calls_before=64 after=8`.

## 7. Records to check on the next boot (q3dm17 with the same bots)

- `[3d] prof`: page c0581000 (`udivmod64`) should leave the top list. Page c0583000 (`memcpy`) should fall from
  2.31 ms a frame. Page c100c000 (store) should stay about 6.7 ms. `prof64` line c03b1e00 should fall from 0.23.
- `[3d] store`: direct and queue µs per word stay at 44-52 ns (no change expected). The `store-path` record keeps
  `nmi_in_line=0`.
- `[3d] control`: `submit_us` and `verify_us` per control. `verify_us` carries the copies.
- `[3d] second` fps on q3dm17: 20.2 before, 20.5-20.9 estimated.
- `[3d] driver fence_poll_us` on the first map stays GPU-bound at about 650 ms a second.

## 8. Remaining gaps

- None of the per-call costs are measured on a Pentium III: REP start-up with ECX = 0, `__udivdi3`, RDTSC and
  the call overhead. The estimates above take the boot 147 page shares as an upper bound.
- The `[3d] prof` top lists are truncated. Page c0581000 also holds the entropy pool, so the `udivmod64` share is
  between the visible `prof64` lines (0.10) and the page (0.57).
- quake3.exe is stripped, and no recorded Quake III trace exists for P1.
