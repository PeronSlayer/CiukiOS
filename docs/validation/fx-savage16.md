# fx-savage16: Quake III on the Savage, 16-bit modes on Mesa, texture memory, GPU-bound frame time

Directive: `docs/directives/fx-savage16.md` (in git history). Written 2026-11-17 (checked
with `date -Is`: 2026-11-17T19:47+01:00). Host evidence only: no QEMU run,
image build or hardware run. The trial log `build/codex/q3-upd8-1918.log`
was read in place with targeted searches.

## 1. What the trial log shows

| Mode | Record | Value |
| --- | --- | --- |
| 640x480x32 | `[3d] mesa open ... texture_bytes` | 10547200 |
| 800x600x32 | `[3d] mesa open ... texture_bytes` | 7704576 |
| 1024x768x32 | `[3d] mesa open ... texture_bytes` | 2879488 |
| 512x384x16 | `[3d] admission source=functional_cache ... width=512 height=384` | admitted |
| 512x384x16 | `[gl] path=mmx-sse1 phase=select reason=target_unqualified ... depth=16 stencil=0` | old encoder |
| 512x384x16 | `[gl] mesa phase=open result=refused error=-95` | Mesa refused |
| 512x384x16 | `[3d] runtime state=reserve ... texture_bytes=262144` | minimum pool |

In game at 800x600x32 (per second): `control_us` 75-235 ms, of which
`submit_us` 24-149 ms and `fifo_wait_us` 0-76 ms; `present_us` 110-520 ms;
`fence_poll_us` 157-555 ms; `fifo_avg` about 32300 of 32800 entries;
`stalls` 1500-10800. Between frames 600 and 1200 the Mesa client sent
25,040,964 words, about 41,700 words per frame. The game thread was blocked
in `Render3D` for 540-580 ms of each second (`[win32] activity`), while the
display worker ran 339-415 ms (`[3d] tasks`, `[3d] cpu display_us`).

## 2. Sources

All files are in the vendored, hash-checked trees.

- **Mesa 7.11.2** (`third_party/mesa-7.11.2/`,
  https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2):
  - `src/mesa/drivers/dri/savage/savage_xmesa.c`
    - 191-201: `savageInitDriver` takes `cpp`/`zpp` from the DDX, and
      `cpp == 2` selects `DV_PF_565` for the front buffer.
    - 977-997: `savageInitScreen` offers depth 16, stencil 0 when `cpp == 2`,
      and depth 24, stencil 8 otherwise.
    - 205-237, 379-409: the card heap (`textureOffset`/`textureSize`) and an
      optional AGP heap. `texture_heaps` defaults to ALL (line 96), so a
      context uses both heaps when the DDX provides AGP.
    - 411-415: `texture_depth` defaults to FB, which means 32-bit texels at
      `cpp == 4` and 16-bit texels at `cpp == 2`.
  - `src/mesa/drivers/dri/common/texmem.c` 64-73 and 702-709:
    `driCreateTextureHeap` truncates the heap to a power-of-two granularity
    of size/16 and runs Mesa's own LRU eviction (`driAllocateTexture`).
  - `src/mesa/drivers/dri/savage/savagetex.c` 652-700:
    `savageChooseTextureFormat`. Unsized `GL_RGB`/`GL_RGBA` follow
    `texture_depth`. `GL_RGB5`/`GL_RGBA4` (Quake III `r_texturebits 16`)
    select 16-bit formats.
  - `savageioctl.c` 440-474: `savageSwapBuffers` waits for the previous
    swap's event before it queues the next swap ("limit the lag to one
    frame").
  - `savagetex.c` 1036-1049: with Savage DRM below 2.3 (as the CiukiOS loader
    reports), a texture upload first runs `WAIT_IDLE_EMPTY_LOCKED`.
- **xf86-video-savage 2.3.9**
  (`third_party/xf86-video-savage-2.3.9/upstream/src/`,
  https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2):
  - `savage_accel.c` 1290-1410, `SavageInitAccel` with DRI:
    - tiled buffer size uses 64-pixel tiles at 16 bpp and 32-pixel tiles at
      32 bpp;
    - the front buffer is the screen (`frontOffset = fbOffset`);
    - `textureSize = videoRambytes - 4096 (cursor) - cobSize - bufferSize - 2 * tiledBufferSize - 0x200000`;
    - a heap below 512 KiB is dropped;
    - depth and back buffers sit just below the texture heap.
  - `savage_dri.c` 1100-1138, `SAVAGEDRIScreenInit`: `zpp = cpp`,
    `logTextureGranularity = max(mylog2(textureSize/16), 16)`, `textureSize`
    truncated to it, AGP texture handle/size.
  - `savage_dri.c` 366-445, `SAVAGESetAgpMode`/`SAVAGEDRIAgpInit`:
    `drmAgpAcquire`, `drmAgpEnable(mode)` with the 1x/2x/4x rate bits,
    `drmAgpAlloc`, `drmAgpBind`, then the AGP maps (textures, DMA buffers).
  - `savage_driver.c` 1900-1947: COB at the top of the CR36-probed memory,
    cursor right below.
- **Linux v6.1.100 savage DRM**
  (`third_party/linux-savage-drm/`,
  https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100):
  - `savage_bci.c` 746-756: `savage_do_init_bci` finds the AGP texture map
    from `agp_textures_offset`.
  - `savage_state.c` 91-122: `savage_verify_texaddr` checks local addresses
    against `texture_offset/size` and AGP addresses against `agp_textures`.

## 3. Decisions

### 3.1 16-bit colour on Mesa: every admitted mode is trusted (defect class)

- **Root cause.** The kernel and the Mesa client already supported cpp=2:
  - `mesa_drm.c` accepts `color_bits` 16 with `depth_bits` 16;
  - `savage3d_mesa_present` copies an RGB565 front with 16-bit descriptors.

  The refusal came from the owner's target table. With the precision gate
  off (owner decision 2026-11-10, driver method rule 1), the probe marks
  exactly three sizes as trusted: 640x480, 1024x768 and 800x600.
  `select_target` copied flags only for those sizes. For 512x384, and any
  other size, `fullsize_qualified` and `color565_qualified` stayed false, so:
  - `mesa_open` answered `-EOPNOTSUPP` (-95);
  - the old encoder reported `target_unqualified`.
- **The defect class: functional trust keyed to probe resolutions.**
  - Quake III's mode table, and DOS/Win32 games in general, use 320x240,
    400x300, 512x384, 960x720 and other sizes.
  - The budgets in `select_target` also assumed 32 bpp colour at every mode,
    so a 16 bpp mode left half its colour planes' memory idle.
- **Fix** (`savage3d_owner.c`, `select_target`):
  - With the precision gate off, once the minimum has trusted a target,
    every mode that `savage3d_mode_heap` admits gets the same trust (full
    size, perspective, D24/S8, RGB565).
  - With the gate on, only measured targets stay qualified, as before.
  - Budgets use the mode's own bpp: two colour planes at `fb->bpp`, a D24/S8
    plane (4 bytes) or D16 plane, plus the guards and scratch.
- **Depth with 16-bit colour stays upstream.**
  - `savageInitScreen` offers only depth 16 at `cpp == 2`, and the DDX sets
    `zpp = cpp`.
  - `mesa_open` keeps refusing RGB565 with D24. That refusal now has a test.
  - Quake III at `r_colorbits 16` asks for depth 16 and stencil 0, as the
    trial log shows.
- **Still limited.** `savage3d_mode_heap` refuses modes wider or taller than
  1024. Modes such as 1152x864 and 1280x1024 keep the old path. This is a
  separate limit, unchanged here.

### 3.2 Texture memory: upstream heap rule; AGP not portable in this step

- **Card heap = what the client's planes leave** (`mesa_open`).
  - The pool used to be `heap_end - device.texture_bytes`, which is the
    budget for the owner's own encoder.
  - It is now everything from `depth + depth_plane + guard` to the heap end,
    less one guard page. This is the `SavageInitAccel` rule (textures take
    the rest).
  - Mesa's `driCreateTextureHeap` then applies its own granularity and LRU,
    unchanged.
  - CiukiOS keeps only its guard pages between planes. The DRM client owns
    the heap exclusively: `drm_dispatch` refuses OPEN beside a hardware
    context, and `render3d` creates none beside a DRM client.
  - No change to the DDX's `logTextureGranularity`: Mesa 7.11.2 stores that
    field but never uses it (texmem.c computes its own).
- **Expected Mesa texture heap on the trial layout.**
  - Inputs: firmware total 15532032 bytes, cursor at 15527936, heap starting
    after the scanout.
  - "Mesa usable" is the heap after texmem.c truncation.
  - Old figures for the 32 bpp modes are the logged ones.

| Mode (Z) | Old `texture_bytes` | New `texture_bytes` | Mesa usable |
| --- | --- | --- | --- |
| 320x240x16 (D16) | refused (-95) | 14872576 | 14.0 MiB |
| 512x384x16 (D16) | refused (-95) | 13922304 | 13.0 MiB |
| 640x480x16 (D16) | about 11.1 MB | 13037568 | 12.0 MiB |
| 640x480x32 (D24) | 10547200 | 10579968 | 10.0 MiB |
| 800x600x16 (D16) | about 8.7 MB | 11497472 | 10.0 MiB |
| 800x600x32 (D24) | 7704576 | 7737344 | 7.0 MiB |
| 1024x768x16 (D16) | about 4.5 MB | 9203712 | 8.0 MiB |
| 1024x768x32 (D24) | 2879488 | 2912256 | 2.75 MiB |

- **What the table means for Quake III.**
  - Quake III loads about 11 MB of 32-bit textures (fx-savagecob §3), which
    is about 5.5 MB as 16-bit texels.
  - At 16 bpp, `texture_depth` FB gives 16-bit texels for unsized formats,
    so every 16 bpp mode up to 1024x768 holds the working set without LRU
    eviction.
  - 1024x768x32 cannot: three 3 MiB planes plus the 3 MiB scanout leave
    2.75 MiB.
- **Why 1024x768x32 stays short.**
  - Upstream's front buffer is the screen. CiukiOS renders into a private
    tiled front and copies it to the lease scanout at present. Earlier lead
    decisions (fx-mesasavage review, fx-q3swap) require that the client never
    writes the visible framebuffer; that model is unchanged here.
  - That copy costs one colour plane: 3 MiB at 1024x768x32.
  - Upstream would give about 4.4 MiB on this card's firmware total, after
    its 2 MiB pixmap cache. It too would evict at 1024x768x32 without AGP.
  - Two upstream options reduce the load without any CiukiOS change:
    Quake III `r_texturebits 16` (sized `GL_RGB5`/`GL_RGBA4`), or
    `r_colorbits 16`.
- **AGP heap: documented as not portable in this step.** What upstream needs:
  - **agpgart.** CiukiOS has none (no GART/GATT code in `src/kernel`). It
    would need the Linux `drivers/char/agp` backend, the generic GATT code
    and the Intel host-bridge driver for the trial machine's 830-family
    bridge:
    - a physically contiguous GATT;
    - binding of uncached pages;
    - TLB flush;
    - the aperture size register;
    - `agp_generic_enable` rate/SBA negotiation for both bridge and card.
  - **The DDX sequence.** `SAVAGESetAgpMode` and `SAVAGEDRIAgpInit`, plus the
    Savage-side AGP setup. The current transport is PIO only, and the DMA
    buffer maps are not ported (`enable_vdma` is off).
  - **Verifier and client.** The Linux verifier already accepts
    `agp_textures` (`savage_verify_texaddr`). However, `mesa_drm.c` refuses
    `agp_textures_offset`. The CiukiOS client has no GPU mapping, so
    uploads into AGP pages would need a new kernel path and a lease and
    quarantine rule for system pages the GPU reads.
  - **Validation.** None of this can be validated on QEMU: QEMU has no
    AGP Savage. A bus-master fault on the AGP bus hangs the machine. It
    needs its own directive and hardware evidence.

  AGP is also the upstream remedy for the PIO cost (§3.3): command and
  vertex DMA from AGP memory.

### 3.3 `control_us`: what it is

- `control_us` is the wall time of the Mesa DRM controls (CMDBUF,
  EVENT_EMIT, EVENT_WAIT, INIT) as seen by the display worker. It contains
  three parts:
  1. **PIO submission** of the verified stream (`submit_us`). Every word is
     an uncached MMIO write to the BCI window. At about 41,700 words a frame
     and 0.3-0.45 us a write, this is 12-19 ms a frame. Its `fifo_wait_us`
     part is time spent waiting for COB credit, which is GPU backpressure.
     The trial's `fifo_avg` of about 32300 of 32800 entries and 4000
     stalls/s mean the COB was full: the GPU limits the frame rate.
  2. **Mesa's own EVENT_WAITs**:
     - `savageSwapBuffers` waits for the previous swap;
     - texture uploads wait for idle;
     - EVENT_EMIT waits when 64 logical events are outstanding.
  3. **The pinned Linux verifier**: `preflight`, then `savage_bci_cmdbuf`
     copying and re-emitting the stream. This is the only CPU work in
     `control_us` that is not waiting on the GPU.
- **New record**:
  `[3d] control pid= controls= control_us= submit_us= event_wait_us= verify_us=`,
  where `submit_us` is the part of `control_us` spent submitting and
  `verify_us` is the remainder.
- **Avoidable CPU cost.**
  - The upstream transport has no CPU-side saving that does not change its
    sequence. Per-vertex validation costs about 5,000 checks a frame (tens of
    microseconds), and the state re-emission at each command buffer is about
    1% of the words.
  - The PIO words themselves are what the CPU spends. Only DMA (AGP, §3.2)
    removes them.
  - This step changes the GPU load instead:
    - 16 bpp modes now run on Mesa, which halves colour/Z bandwidth and
      texel size;
    - 1024x768x16 and 800x600x16 no longer evict textures.
  - The one remaining serialization is a CiukiOS deviation, recorded for the
    lead.
    - `savage3d_mesa_present` drains the whole queue before it copies the
      private front to the scanout. The CPU therefore cannot build frame N+1
      while the GPU finishes frame N.
    - Upstream allows one frame of lag: its swap waits for the previous
      swap's event, not the current one.
    - The present drain exists because guard sampling and the front copy
      require strict idle (`cpu_safe`).
    - Queueing the copy into the ordered Mesa stream would let CPU and GPU
      overlap. That is a transport change with hardware risk, outside this
      directive. The new `[3d] gpu` record measures how much it would gain.

### 3.4 Logs

- `[3d] mesa open ... cpp=<2|4> zpp=<2|4> heap_bytes=<n>`, once per lease.
- **`[3d] gpu busy_us= pending_us= window_us= wait_us= frames= pid= bound=`**,
  every second.
  - The values come from reads the owner already makes (no extra register
    access); the logic is `owner.c` `gpu_*`.
  - `busy_us` is a lower bound of GPU busy time. It counts only time the
    engine provably held work:
    - a fully written batch whose event was still pending at a later read;
    - a FIFO credit wait with no batch outstanding;
    - a synchronous completion wait, up to its last busy read.

    A queue read that shows no word ends the proof.
  - `pending_us` adds the observation latency, which depends on how often
    the worker polls.
  - `wait_us` is the CPU time spent waiting for the GPU: completion polls
    plus FIFO credit.
  - `bound` takes one of three values:
    - `gpu`: busy at least 80% of the window;
    - `cpu`: busy below 80% and the CPU waited less than 20% of the window;
    - `mixed`: anything else.
  - Checked against a timed bus/GPU model (`savage_cob_test.c`). Proven busy
    never exceeds the model GPU's own busy time:
    - GPU-bound frames: 532.8 ms proven of 540.0 ms true;
    - the trial-like 45 ms frame: 262.8 ms of 270.0 ms;
    - CPU-bound frames: 0.04 ms proven of 18 ms true, with waits of 0.08 ms.

## 4. Tests

- **`tests/host/savage3d_owner_test.c` variant 73** (in `test_render3d.py`
  `test_owner`). Eight lease/mode cycles:
  - modes 512x384x16, 320x240x16, 400x300x32, 1024x768x16, 800x600x16,
    640x480x32, 960x720x16 and 1024x768x32;
  - checks: trust, per-bpp budgets, Mesa OPEN, upstream layout, texture
    heap equal to the remainder, `cpp`/`zpp` in the open record, RGB565+D24
    refused, close.
  - It fails on the old code at the first mode (512x384x16: not qualified,
    Mesa -95).
- **`tests/host/mesa_savage_test.c` `rgb565_frame`.** The complete Mesa
  driver at cpp=2 through the pinned Linux verifier:
  - 16-bit destination and Z tiles;
  - 16-bit texels;
  - swap, with no rejection.
- **`tests/host/savage3d_async.inc`.** RGB565 Mesa front presented to a
  16 bpp lease scanout: 16-bit descriptors, centring, guards. A 32 bpp
  client is refused on a 16 bpp scanout.
- **`tests/host/savage_cob_test.c` `gpu_estimate`.** The GPU estimate
  against the timed model; the old code has no estimate.
- **`tests/host/mesa_perf_records_test.c`.** The new `[3d] control` and
  `[3d] gpu` records and their `gpu`/`cpu`/`mixed` classification.
