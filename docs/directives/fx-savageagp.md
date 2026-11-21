# fx-savageagp — AGP and the command transport of the Savage 3D working like upstream, at full speed (owner 2026-11-21 12:11)

Owner: "Fai funzionare anche DMA E AGP". AGENTS.md driver method: trust the hardware like Windows 98/Linux, copy
working sequences faithfully (record file and version), port complete upstream drivers (rule 3). Area method
(docs/directives/fx-areas.md). Model claude-opus-5-5, effort xhigh. Base wt/beta-img53L (c7a0faa45). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-savageagp. No commits, no QEMU, no image builds; the lead runs the trial machine.
Sibling lane fx-q3stab (kernel panic in identity_change, Quake III quit/End Task, process exhaustion) runs in
parallel: do not touch src/kernel/fs/vfs.c or the End Task/lease-revoke paths it owns.

## Facts already established (verify, do not re-derive)

- Trial machine: ThinkPad-class laptop with S3 SuperSavage IX/C on AGP (Intel 830MP host bridge). Upstream
  xf86-video-savage 2.3.9 savage_driver.c ~1597-1602: `if ((CommandDMA || VertexDMA) && Chipset == S3_SUPERSAVAGE)
  "DMA is not supported on SuperSavages." CommandDMA = VertexDMA = FALSE` (source in
  build/downloads/batch2/src/xf86-video-savage-2.3.9). Linux savage DRM (third_party/linux-savage-drm, v6.1.100)
  then uses its faked DMA: the DMA buffer is copied into the BCI with MMIO writes. CiukiOS's mesa_drm.c does the
  same (`savage_fake_dma_flush`) — records say `transport=pio dma=0`. AGP texturing IS supported upstream on this
  chip (agpMode, agpSize 16 MB, `dma_type = SAVAGE_DMA_AGP` for agp_textures) and is CiukiOS's `display3d agp=1`.
- Netlog boot-000048-d44cde08 (read in place, private), Quake III menu with agp=0: 24 frames/s, every second
  `fifo_wait_us≈720000`, `stalls≈700`, `fifo_sleeps≈700 sleep_us≈720000`, `fifo_avg≈24600 fifo_max=32807
  cob_entries=32768`, `gpu busy_us≈pending_us≈window_us bound=gpu`; timedemo 12-17 frames/s, td_fps 20.
  Linux `savage_bci_wait_fifo_s4` polls `SAVAGE_ALT_STATUS_WORD0` every microsecond (`udelay(1)`, up to
  SAVAGE_DEFAULT_USEC_TIMEOUT) and writes as soon as there is room; CiukiOS (src/kernel/drivers/video/s3savage/
  owner.c wait loop, fx-q3disp low-water mark) lets FIFO+COB fill, then sleeps ~1 ms per wait and refills only from
  half. Whether the GPU is really saturated or idles during those sleeps is not proven ("busy" = work pending).
- agp=1 froze the whole machine on upd12j (dc333585) in the first match frame during the ~12 MB texture load; gq3/
  gq3b added `[accel] savage 3d-hang`, `event-late`, `[agp] bind ... pinned=`, flip-claim waits and GART pinning;
  no agp=1 run has happened since (11:18 today's run silently stayed on agp=0).

## Work

1. DMA: confirm from every upstream source (X.Org savage 2.3.9, Mesa 7.11.2 savage DRI, Linux savage DRM, S3
   SuperSavage documentation if available) that command/vertex DMA is unsupported on S3_SUPERSAVAGE and record it in
   docs/validation/fx-savageagp.md; if any upstream enables it for this chip, port that path exactly; otherwise keep
   the faked DMA and name it honestly in the records (`transport=fake-dma`).
2. Transport speed: make the BCI flow control what Linux does (poll the status word, write as soon as there is room,
   COB size and BCI threshold as the DDX programs them for SuperSavage), remove CiukiOS's own sleep/low-water policy
   where it idles the GPU, and prove which side bounds the frame rate with real GPU-idle measurement (status word
   sampling / event tags), not "work pending". Find reference frame rates for the SuperSavage IX with Quake III
   (Windows 98 S3 driver, Linux Mesa savage) and set the target from them.
3. AGP: audit the agp=1 path step by step against upstream — Linux agpgart intel-agp/intel-gtt for the 830MP (GATT
   setup, aperture, cache/chipset flush on bind), xf86-video-savage savage_dri.c AGP init (mode, size, AGP command
   register, BIU/AGP control), Linux savage DRM agp_textures, Mesa savage texture heaps (AGP heap) — and fix every
   deviation. Make the freeze class impossible to hide: before any GPU fetch from AGP, the pages must be bound,
   pinned and flushed; a GPU that stops consuming (status word frozen) is detected, reset with the qualified Savage
   reset sequence and reported, and the next boot falls back to agp=0 with a clear record (Windows' DirectX
   "AGP texture acceleration" off). Prepare the hardware procedure the lead runs: `ciuki-update display3d agp=1`,
   restart (verify the new boot id), `ciuki-areatest start only=games.q3`, the records to read.
4. Host tests (fake BIU/GART/status word: flow control, AGP bind/flush order, stall detection and fallback); suites
   green (tests/host/test_mesa_savage.py, test_agpgart, savage owner/display tests, test_presenter_display, q3perf).
   Report build/codex/fx-savageagp-report.md with the before/after model figures and the hardware procedure.
