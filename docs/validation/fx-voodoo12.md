# fx-voodoo12 round 1: Voodoo Graphics and Voodoo2 kernel owner (host evidence)

Directive: `docs/directives/fx-voodoo12.md`. Contract:
`docs/design/f7-family-3dfx-voodoo.md`, section "fx-voodoo12". Date: 2026-11-25.
No QEMU, image or hardware evidence exists. No stock QEMU models a 3dfx board.

## Research and sources

- Glide3x sst1 (Voodoo Graphics) and cvg (Voodoo2) come from sezero/glide
  `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`, the same commit as the h5 tree. The
  lead's cache is a clean git checkout. The 148 files of the two Linux builds were
  vendored byte for byte into `third_party/glide3x/glide3x/{sst1,cvg}` (hashes in
  `third_party/glide3x/SHA256SUMS`). The SST-96 (Rush) init and the test programs
  were left out.
- Mesa 7.7.1 was downloaded on 2026-11-25 from
  <https://archive.mesa3d.org/older-versions/7.x/7.7.1/MesaLib-7.7.1.tar.bz2>. Its
  SHA-256 is `dc44f73e50d2ccdb96e7b72cc71e56024c198a228112c69c5e86dbc610fd4e84`,
  equal to the value fx-tdfxold recorded. 22 files were vendored into
  `third_party/mesa-7.7.1`: `drivers/glide` (15), `x11/fxmesa.h`, `x11/xm_glide.*`,
  `configs/linux-glide` and the licence documents, with `UPSTREAM.json`,
  `SHA256SUMS` and `NOTICE.txt`. `fxapi.c` hashes to `72b6d328…0c3bbf87`, equal to
  the 7.7 bytes fx-tdfxold cited.
- Linux v6.1 `drivers/video/fbdev/sstfb.c` (`428410a7…eaaf`) and
  `include/video/sstfb.h` (`dea22334…6b01`) were extracted from
  `build/downloads/batch2/linux-6.1.tar.xz` and read for the PCI initEnable/VCLK
  writes, DAC detection and the integer PLL. The design table lists the cited
  ranges.
- Windows 98 Resource Kit `wrkc24_3.htm:459-467` (`d4a5b4b5…bd1d`): a secondary
  display needs a PCI/AGP device with a Windows 98 secondary-display driver. The
  Voodoo boards have no such driver, so they stay 3D-only next to the primary
  adapter.

Facts the implementation relies on, all read in the vendored bytes:

- Glide cvg takes the monitor in `grSstWinOpen`, through
  `sst1InitVideoBuffers(..., FXTRUE)` (gsst.c:734-739).
- `grSstControl(GR_CONTROL_ACTIVATE)` calls `sst1InitVgaPassCtrl(base, 0)`
  (gsst.c:1805-1830). Mesa 7.7.1 maps it to `grEnable(GR_PASSTHRU)`
  (fxglidew.c:64-79).
- The default polarity is `vgaPassthruDisable = SST_EN_VGA_PASSTHRU`
  (sst1init.c:391-394).
- The DAC detection order is ICS, AT&T, TI (dac.c:219-223).
- The command FIFO setup, the LFB lock and the shutdown sequences are those cited
  in the contract.
- `sst1InitFillDeviceInfo` measures memory and TMUs by rendering and reading back
  (info.c:45-632).

## Host evidence

`tests/host/test_voodoo.py` is listed in `scripts/test/host_kernel_tests.sh` and
runs three tests:

1. `test_scenarios` runs `voodoo_test.c` on the real `voodoo_hw.c`,
   `voodoo_verify.c` and `voodoo_owner.c` with the chip model
   `tests/host/voodoo_model.h`, under ASan and UBSan.
   - **init**: eight boards bring up, cover detection and run the video mode.
     They are Voodoo2 12 MiB (ICS), 8 MiB (AT&T) and 1 TMU 4 MiB (TI), and
     Voodoo Graphics 4, 6 and 2 MiB, 2 TMUs, and 1+1 MiB (2 MiB).
     - Each board's DAC, FBI memory, TMU count and TMU memory are found by the
       init library's method.
     - The initEnable sequence starts 1, 3, 5, 3, 7, 3, and every value stays
       within the owned bits.
     - No fbiInit/video write happens without INITWR.
     - The PLLs equal sstfb's integer result for 16 MHz and the mode clock. The
       graphics clock follows `sst1InitCalcGrxClk`.
     - The memory-FIFO row base is (ncol + naux) * memOffset.
     - The command FIFO starts at 450 pages for 640x480 2C1Z.
     - Shutdown ends with initEnable 0 and the relay on VGA.
     - The 1 MiB board refuses 640x480 before any video write.
   - **relay**: claiming touches nothing. One session per board; foreign
     processes are refused.
     - Full screen takes the desktop's grant, then the relay.
     - A mode change gives it back and the session continues.
     - A refused grant leaves the relay on VGA.
     - A crash gives it back and marks the session LOST (EPIPE). Close, then a
       new full-screen session, both work.
   - **triangle_cvg**: packets are verified and replayed into the command FIFO.
     - Triangle, swap and window copy work: the red triangle reads back, and the
       client's lfbMode is restored.
     - Twelve refusals are rejected with no store reaching the model and an
       unchanged shadow: fbiInit0, clip, no clip, draw buffer 2, LFB y = height,
       page fill into the FIFO pages, a non-fill blit, JSR, packet 2, a mid-stream
       jump, cmdFifo registers and trexInit.
     - The accepted forms work: LFB y = height - 1, a page fill inside the
       buffers, and Glide's wrap jump, which is consumed.
     - 6000 triangles wrap the 256 KiB ring twice.
     - LFB/texture records run inside `sst1InitLfbLock/Unlock`, with no
       lock-violation count.
     - Sensitivity: the refused stream written straight into the ring does
       produce pixels outside the screen and inside the FIFO pages, and an
       unbracketed CPU LFB store is counted.
   - **triangle_sst1**: Voodoo Graphics records (Ftriangle, LFB, texture) are
     accepted and rasterized with no pixel outside the screen. Seven refusals:
     fbiInit1, alt-map, LFB y = height, TMU1 on a 1-TMU board, a setup register,
     clutData and an odd 16-bit LFB store. There are no packets on SST-1.
   - **fault**: a hung engine during bring-up stops within the bound and gives
     the monitor back. A hang during a full-screen session times out, gives the
     monitor back and marks the session LOST. The board comes back for a new
     session. An unsupported mode refuses before the relay moves.
   - **pick**: the first 0001/0002 function is used and the others are reported.
   - **wire**: the `CM_VOODOO_*` dispatch, including size, flag, process and
     read-range refusals.
2. `test_kernel_objects`: the three files compile with `scripts/build_kernel.py`
   CFLAGS and link partially (`ld.lld -r`). The listing contains no x87, SSE or
   MMX mnemonic. The directory is not linked into the kernel yet.
3. `test_vendored_bytes`: every sst1/cvg entry of `third_party/glide3x/SHA256SUMS`
   and every Mesa 7.7.1 file matches its hash. The archive hash is checked, and so
   are the upstream relay facts above.

The model is not a cycle model. It contains a flat-colour rasterizer and a 4x4
ordered dither with unique 16-pixel sums: what the init library's
`initSumTables` requires of the real dither, not a copy of 3dfx's table. These
results are evidence for the CiukiOS code paths, not for silicon.

## Not covered in round 1

These are open: the kernel binding, the store seam and glue, the Mesa 7.7.1 core
and the `ciukigl-voodoo{1,2}.dll` modules, the opengl32 selection policy (a lead
decision), `sst1InitSetClkDelays`/`MeasureSiProcess` and `sst1InitMonitorDetect`,
and clearing TMU memory between sessions. The design document records the
evidence each piece needs.
