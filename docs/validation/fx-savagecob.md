# fx-savagecob: Savage command overflow buffer, Quake III submission cost

Directive: `docs/directives/fx-savagecob.md` (in git history). Written 2026-11-17 (checked
with `date -Is`: 2026-11-17T15:33+01:00).

## 1. Hardware figures that started this

Trial machine, SuperSavage/IX 5333:8C2E, Quake III 640x480x32 through Mesa
savage over the CiukiOS Linux DRM port (records from the fx-q3front log,
read in place):

| Record | Per second | Per frame (15 fps) |
| --- | --- | --- |
| `[3d] second frames` | 14-15 | 66-70 ms |
| `[3d] driver submit_us` | 620-640 ms | 42.7 ms |
| `[3d] driver fifo_wait_us` | 420-465 ms | 29.4 ms |
| `[3d] driver present_us` / `fence_poll_us` | 95-101 ms / 93-99 ms | 6.7 ms / 6.6 ms |
| `[3d] queue stalls` / `fifo_samples` | 4100-4350 / 19000-20000 | 280 / 1300 |
| `[3d] tasks k:display` | 670-716 ms | |
| `[3d] tasks g:quake3` (user/kernel) | 70-87 / 22-31 ms | 7 ms |

The display worker spends two thirds of each frame waiting for space in the
32-entry BCI queue, because the CiukiOS glue requested DisableCOB. The
present is almost entirely the fence wait for the GPU (`present_us` and
`fence_poll_us` differ by about 2 ms per second): the swap blit itself costs
about 0.1 ms per frame.

## 2. Sources

All quoted lines are in the vendored, hash-checked trees.

- **X.Org xf86-video-savage 2.3.9**
  ([release](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `third_party/xf86-video-savage-2.3.9/upstream/`):
  - `man/savage.man` 160-166 and `ChangeLog` (2005-01-31, Felix Kuehling):
    "3D acceleration requires the COB to work", default DisableCOB "off"
    (use the COB). The man page also notes a "supposed" COB coherency problem
    on some Savage4-and-newer chips as the reason for the option.
  - `src/savage_driver.c` 1690: `psav->disableCOB = FALSE`.
  - 1577-1603: CommandDMA and VertexDMA default on, but "DMA is not supported
    on SuperSavages" (1601) turns both off. Command DMA also exists only in the
    AGP branch of `savage_dri.c` (`SAVAGEDRIAgpInit`, 446-458).
  - 1815-1871: "Unlock system registers" (CR38 = 48h), then CR36 (CONFG_REG1)
    sizes the installed memory (`RamSavageMX` for SuperSavage, CR68 bits 7:6
    for the Savage4 4x2Mx32 case). 1885-1900: the VBE TotalMemory is used
    only if that probe yields nothing.
  - 1903-1946: the 128 KiB COB at `(videoRambytes - cobSize) & ~0x1ffff`,
    cobIndex 2 on Savage4-class parts, `bciThresholdHi = cobSize/4 + 32 - 2560`,
    the cursor 4 KiB below the COB.
  - 1669-1673: SuperSavage forces DisableTile (openSUSE bug 805380);
    3277-3284: direct rendering requires a tiled framebuffer and the COB.
  - `src/savage_accel.c` 155-195 `SavageInitialize2DEngine`: MM48C14 =
    `(cobOffset >> 11) | (cobIndex << 29)`, MM48C18 |= 0Ch (BCI + COB).
  - `src/savage_dri.c` 740-776 `SAVAGEDRIKernelInit`: `cob_size = cobSize/4`
    entries and the thresholds go to the DRM.
- **Linux v6.1.100 `drivers/gpu/drm/savage`**
  ([tree](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100),
  `third_party/linux-savage-drm/`):
  - `savage_bci.c` 103-121 `savage_bci_wait_fifo_s4`: `maxUsed = cob_size +
    SAVAGE_BCI_FIFO_SIZE - n`, used count `& SAVAGE_FIFO_USED_MASK_S4`.
  - 523-556 `savage_fake_dma_flush`: PIO, `BEGIN_BCI(page used)` per
    `SAVAGE_DMA_PAGE_SIZE` (1024 dwords, `savage_drv.h` 81) page, each from the
    BCI window start. 697-699 and 780-815: without a command DMA map
    the driver "falls back to faked command DMA".
- **Linux savagefb** (`drivers/video/fbdev/savage/savagefb_driver.c`,
  `savage_init_hw`): the same CR36 tables. It is 2D only and runs SuperSavage
  without a COB; it has no 3D and no DRM path.
- **Mesa 7.11.2** ([archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
  `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/`):
  - `savageioctl.c` 440-474 `savageSwapBuffers`: one `SAVAGE_CMD_SWAP`
    (DRM `savage_dispatch_swap`, a back-to-front blit per cliprect), at most
    one frame of lag.
  - `savageioctl.c` 119-293 and `savage_xmesa.c` 750-781: the full-screen
    page flip (`savage_BCI_swap`, `savageOpenFullScreen`) is compiled out
    (`#if 0`).

## 3. Decisions

1. **Command path: COB plus PIO ("fake DMA"), as upstream on SuperSavage.**
   X.Org disables command and vertex DMA on SuperSavage, and command DMA needs
   an AGP mapping anyway. Linux then uses `savage_fake_dma_flush` with
   `savage_bci_wait_fifo_s4`. The DRM verifier port already is that fake-DMA
   path. The change is in the transport credit and in the layout.
   - Shadow status (DRI enables it by default) is not adopted. It needs a
     bus-master status page in system memory. Linux reads MMIO
     (`savage_bci_wait_fifo_s4`, `savage_bci_wait_event_reg`) when no status
     page is given, which is what the port does.
2. **DisableCOB off for every family (the upstream default).**
   - `platform.c` (native DDX lease) and `owner.c` / `engine_ddx.c` (the
     2D/3D owner) both use `savage_ddx_cob_plan`.
   - Savage4-class parts fall back to the upstream DisableCOB option only when
     no COB fits. Savage3D/MX and Savage2000 still require theirs.
   - New records: `[accel] savage cob ...` and `[savage-ddx] step=cob ...`.
3. **Memory size for the COB: the upstream CR36 probe.**
   - The trial firmware reports 15532032 bytes (VBE TotalMemory). With that
     total the upstream formula gives a COB ending at 0xEC0000, not on the
     4 MiB boundary the driver requires (f2-112). The previous rule ("refuse
     configurations lacking sufficient firmware-reported VRAM") would leave
     the trial machine without a COB.
   - Upstream sizes the memory from CR36 and uses the VBE total only as a
     fallback. `savage_ddx_installed_vram` copies the upstream tables (the
     static-table patch of the Savage4 case is made per call). On the trial
     machine CR36 is expected to report 16 MiB, so the COB goes to
     0xFE0000-0xFFFFFF, cobIndex 2, as X.Org would place it.
   - The cursor, the offscreen rows and the 3D heap keep their
     firmware-total placement whenever the COB lies above that total. The
     texture budget (10.5 MB for Quake III) does not shrink. Quake III loads
     about 11 MB of textures, so a COB placed inside the firmware total at
     the 12 MiB boundary (3 MB less heap) would cause texture thrashing.
   - A probe below the firmware total is not trusted. The firmware total is
     used, which means DisableCOB on Savage4-class parts if no COB fits.
   - **For the lead:** this places 128 KiB of GPU-written memory above the
     VBE total, where X.Org with its default options also puts the COB on
     this chip. It supersedes the f2-112 firmware-total rule for the COB only.
4. **Transport credit (`owner.c`).**
   - `fifo_space`: free = `32 + cob_entries - used`. `cob_entries` is 32768
     with a COB, and 0 without one or on Savage2000, whose count is COB-only
     qwords (X.Org `WaitQueue2K`).
   - Bursts: one 1024-dword Linux DMA page instead of 32 words.
   - The `s->cob_offset` refusals of the 3D owner are removed.
   - The 3D qualification layout key includes the COB offset.
   - `[3d] queue` gains `cob_entries=`.
   - The re-qualified contract is in `docs/design/savage-async-submission.md`
     ("Command overflow buffer").
5. **Mesa front at the scanout: evaluated, not implemented.**
   - Upstream never renders 3D into a linear SuperSavage scanout. DRI needs
     a tiled framebuffer, and SuperSavage forces DisableTile, so X.Org runs
     no DRI there by default.
   - With tiling forced on, the front is the tiled X screen, and the swap is
     still the DRM back-to-front blit. The Mesa page flip is compiled out.
   - The measured present is the GPU fence (93-99 of 95-101 ms/s), not the
     blit. Moving the front would save nothing that matters and would change
     the guard and heap contracts.

## 4. Host model (expected effect)

`tests/host/savage_cob_test.c` drives the production transport
(`savage2d_drm_queue`/`savage2d_drm_finish`) with a timed bus/GPU model:

- 0.45 us per UC BCI write and 1 us per status read;
- 50 ns of GPU parse per word plus the raster time at each draw;
- a 23k-word Quake III frame: 182 surfaces, each a state packet plus 12 vertices;
- 8 command-buffer flushes per frame, with 10 ms of game/Mesa/verifier CPU
  between them;
- a present drain, then 4 ms of desktop.

The GPU time per frame is bracketed by the trial records: 36 ms (waits only)
to 49 ms (submission plus tail).

| GPU ms/frame | COB | frame | fps | submit/frame | fifo_wait/frame | stalls/frame | fence/frame |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 36 | off | 56.4 ms | 17.7 | 42.2 ms | 31.3 ms | 5046 | 0.2 ms |
| 36 | on | 41.3 ms | 24.2 | 10.3 ms | 0 | 0 | 17.0 ms |
| 45 | off | 64.8 ms | 15.4 | 50.6 ms | 39.7 ms | 6438 | 0.2 ms |
| 45 | on | 50.3 ms | 19.8 | 10.3 ms | 0 | 0 | 26.0 ms |
| 49 | off | 69.0 ms | 14.4 | 54.7 ms | 43.8 ms | 7134 | 0.3 ms |
| 49 | on | 54.3 ms | 18.4 | 10.3 ms | 0 | 0 | 30.0 ms |

- The COB-off rows reproduce the trial figures: 15 fps, about 42 ms of
  submission and about 30 ms of FIFO wait per frame.
- The model's stall count is not comparable with the hardware. One model
  poll costs 6 us; on the hardware each failed status read cost about
  105 us, which suggests that the read itself is held while the queue is
  full.
- With the COB, the queue wait disappears (8 queue-space reads per frame, at
  most 13997 entries queued). The GPU time moves to the present's fence, and
  the frame takes about the GPU time instead of CPU plus GPU in series.

## 5. Tests

- `tests/host/savage_cob_test.c` (run by `test_mesa_savage.py`):
  - the layout plan;
  - SuperSavage 3D admission with a COB (old code: `-EOPNOTSUPP`);
  - one status read per frame;
  - a stream larger than the COB waits and never overflows the BCI;
  - the cost model above.
- `tests/host/savage2d_test.c` (production activation): SuperSavage now
  claims `savage-cob` at 0x7E0000 on 8 MiB, programs MM48C14/MM48C18 0Ch,
  logs the plan and releases the COB at stop. The old glue claimed none.
- `tests/host/savage_platform_test.c` `savagecob_cases`: the trial layout
  (15532032-byte firmware total, CR36 16 MiB) claims `savage-ddx-cob` at
  0xFE0000, keeps the cursor inside the firmware total and programs the COB.
  A disagreeing probe falls back to DisableCOB. The old glue fails at the
  `step=cob` record and the MM48C18 bit.
- `tests/host/mesa_perf_records_test.c`: `cob_entries=` in `[3d] queue`.
