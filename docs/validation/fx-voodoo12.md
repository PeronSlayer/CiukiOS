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

## Round 2 (2026-11-25): kernel side

Integration head merged without commit (`wt/beta-img53L` 9372c8d2f). Host
evidence only; no QEMU (no stock QEMU 3dfx model), no image, no hardware.

### Sources added in round 2

Glide3x cvg `init/dac.c` (SHA-256 `05992f99…390d817a`): `sst1InitDacRd/Wr`
:58-113, `sst1InitDacDetect` :173-241 with ATT :268-341, TI :343-416, ICS
:418-470, `sst1InitComputeClkParams` :537-582, ATT search :590-684, TI search
:686-765, `sst1InitSetVidClkATT/ICS` :767-854, `sst1InitSetGrxClkATT/ICS`
:925-1053, `sst1InitSetVidModeATT/ICS` :1128-1204, `sst1InitDacIndexedEnable`
:1264-1371. cvg `init/video.c` (`48860e7f…1df74c03`): the call order of
`sst1InitVideoBuffers` :555-660, `sst1InitSetVidClk` :866-900,
`sst1InitSetGrxClk` :902-976, `sst1InitMonitorDetect` :1256-1337,
`sst1InitSetClkDelays` :1344-1484. cvg `init/util.c` (`75e433f9…72e9f62d`):
`sst1InitIdleWithTimeoutLoop` :97-148, `sst1InitMeasureSiProcess` :970-1046,
`sst1InitCalcTClkDelay` :1055-1104, colour macros :1106-1115,
`sst1InitCheckTmuMemConst` :1117-1154, `sst1InitDrawRectUsingTris`
:1156-1183. cvg `init/info.c` :633-635; `init/sst1init.c`
`sst1InitCaching` :1136-1215; `init/sst1init.h` :189-196 (siProcess bits),
:295 (`SST_GPIO_3`), :442-523 (DAC registers); `init/canopus.c` :59-149 and
`canopus.h` :30 (the unreachable integer branch); `glide3/src/gsst.c`
:820-860 (`monitorDetected` used for SLI only). Voodoo Graphics `initvg/dac.c`
(`dd9e4463…5cb2bb`): the same structure with fixed initEnable values and only
the AT&T search (:515-609, body identical to cvg's ATT, checked by the test).

### Results

| # | Command | Exit | Result |
| --- | --- | --- | --- |
| 1 | `flock build/host/voodoo12.lock nice -n 19 python3 -B tests/host/test_voodoo.py -v` | 0 | 6 tests OK: scenarios, kernel objects (4 files incl. `driver.c`, no FPU mnemonic), binding on the host, binding hooks, Glide clocks, vendored bytes |
| 2 | `python3 -B tests/host/test_voodoo.py --write-clocks` | 0 | `voodoo_clocks.inc` (168 rows) written; test 1 regenerates and compares it |
| 3 | `flock … nice -n 19 bash scripts/test/host_abi_tests.sh` | 0 | abi layout PASS (5084 checks), devctl, desk opcodes PASS |
| 4 | `nice -n 19 python3 -B scripts/gen_api_reference.py` | 0 | `docs/developer-api.md` regenerated |
| 5 | `flock … nice -n 19 python3 -B scripts/hwledger.py generate` / `check` | 0 / 0 | 98 families, 8 evidence entries |
| 6 | kernel-flag compiles of `voodoo_hw.c`, `voodoo_owner.c`, `voodoo_verify.c`, `driver.c` (`build/i686check/voodoo_*.o`), and `-fsyntax-only` of `init.c`, `render3d_transport.c`, `display_present.c`, `display.c`, `process.c` | 0 | `scripts/build_kernel.py` CFLAGS |
| 7 | `test_lock_levels.py`, `test_kernel_boot_statics.py`, `test_worker_loops.py` | 0 | OK |
| 8 | `test_presenter_display.py` | 1 | 15/16; `test_window_present_families` fails on `linuxdrm` and `vmwaresvga` drm tables without WGL tests: directories this lane does not touch, from the merged head |

Scenario output (init matrix, after shutdown: graphics PLL = the 30 MHz
shutdown clock; video PLL = the mode's clock):

```
voodoo2-12mb: dac=1 fbi=4MB tmus=2 tmu=4/4MB grx=70MHz grxpll=65/2/3/10/6 vidpll=125/7/2/8/4 nand=6000 ft=5 tf=8/8
voodoo2-8mb:  dac=2 fbi=4MB tmus=2 tmu=2/2MB grx=70MHz ... nand=4000 ft=4 tf=7/7
voodoo2-1tmu: dac=3 fbi=2MB tmus=1 tmu=2/0MB grx=83MHz grxpll=40/3/2/0/0 vidpll=12/0/1/0/0 nand=6000 ft=4 tf=7/6
voodoo1-4mb/-6mb/-2tmu: Glide's AT&T search on every DAC, no delay measurement (initvg has none)
```

The three Voodoo2 rows exercise both outcomes of the delay test (fast
silicon passes at the reset delay: 7; slow fails: 6), the NAND threshold
(FT 3 below 5000) and the below-80 MHz step, worked out by hand from
`video.c:1344-1484`. The relay scenario checks the texture clear (both TMUs
filled with 0xab before OPEN, zero after), monitor detection at the first
switch (present, then absent) with the gamma ramp reloaded, and a refused
relay opening windowed. The binding fixture
(`tests/host/voodoo_binding_test.c`) runs `driver.c` with its configuration
and BAR0 accesses on the model: boot identity without a hardware access, the
token route, record bounds, OPEN/PACKETS/banded READ (the red triangle read
back as 0xf800), a grant to another program and the secure attention
revoking the relay (the latter while the lock is busy, applied at the
holder's unlock), a foreign full-screen lease or DOS full screen refusing it,
process exit closing the session, and the six-register configuration
allowlist.

The clock oracle compiles Glide's searches with x87 arithmetic; SSE
single-precision runs differ at five TI-search ties (36, 50, 57, 72 and 100
MHz), each proven an exact tie (same (M+2)/((N+2)·2^P)), so the programmed
clock is the same.

## Round 2 (2026-11-25): client side

Details, exact commands and exit codes: `build/codex/voodoo12-r2-glide.md`
and `build/codex/voodoo12-r2-mesa.md` (merged into
`build/codex/voodoo12-report.md`).

- `tests/host/test_voodoo_glide.py` (4 tests): the patches apply exactly to
  the hash-checked vendored files with their 3.2(d) notice; the real Glide3x
  sst1 and cvg builds (C setup, `-m32`, ASan+UBSan) run full-screen,
  windowed and splash sessions through the glue, the verifier and the
  kernel owner on the chip model: pixels of clears, triangles, LFB writes,
  aux writes, region and lock reads and the windowed copy equal the model;
  texels land in TMU memory; out-of-buffer pixels, command-FIFO page hits,
  lock violations, unknown packets and verifier refusals are all 0; every
  unit of both builds compiles for the PE module target.
- `tests/host/test_voodoo_mesa.py` (5 tests, 1 skipped): 468 Mesa 7.7.1
  files verified; the core compiles for host and PE (209 units each); the
  `cm_*` frontend compiles for both chips and profiles and exports exactly
  opengl32's 26 names; drivers/glide is measured against the core (622
  errors over both chips) and its link test is skipped until the core
  decision; 13 opengl32 selection scenarios (full screen, refused relay,
  windowed, environment/registry precedence, Voodoo Graphics and Voodoo2
  modules, no board, refusal fallback, WineD3D capability probe first) pass
  on the production opengl32 units under ASan+UBSan.
- `tests/host/test_mesa_wgl.py` and the light `gallium_module_select_test`
  scenarios pass with the changed `module.c`/`mesa.c`.

Not measured: any fxMesa runtime (GL strings, rendering) and therefore the
GL feature side of the Direct3D question; any real board.
