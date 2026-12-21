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

## Round 3 (2026-11-25)

### Kernel: detection at QUERY, MTRR write combining

Sources added in round 3: Glide sst1 `init/init.c:161-163,257-273` and `init/initvg/info.c:484-490`, cvg
`glide3/src/gpci.c:432-476` and `init/info.c:550-557,566-636` (detection at `grGlideInit`); Glide sst1
`init/initvg/sst1init.c:872-904` (`sst1InitCachingOn`), cvg `init/sst1init.c:1135-1215` (`sst1InitCaching`);
Linux v6.1 `drivers/video/fbdev/sstfb.c` (raw.githubusercontent.com/torvalds/linux/v6.1/..., SHA-256
`428410a7e005b619cd32d3230c6c0ed53f9630d98ea0fea83dc62cc36f52eaaf`, 1538 lines): `:1371-1378` plain `ioremap`, no
MTRR or WC anywhere in the file (so only Glide programs the pairs the directive names).

Host evidence (2026-11-26, `flock build/host/voodoo12.lock nice -n 19`):

- `tests/host/voodoo_test.c` scenario `query` (new): Voodoo2 4+4/4 MiB ICS, 2+2 MiB TI one TMU, Voodoo Graphics
  2+2 MiB AT&T, 4+2/2 MiB two TMUs: the first `CM_VOODOO_QUERY` returns the DAC, FBI/TMU memory and TMU count
  Glide's detection finds, with no video clock written, no relay switch, no command FIFO and initEnable 0 at the
  end (shutdown); the second QUERY makes no register or configuration access; an OPEN afterwards works and a QUERY
  during it touches nothing; a hung engine fails the detection bounded (-ETIMEDOUT), monitor on the VGA, the
  error kept without a second run, the next OPEN brings the board up and refreshes the result.
- `tests/host/voodoo_test.c` scenario `modes` (new): Glide's timing selection without SLI on both chips (120 Hz
  640x480/800x600 on Voodoo2; 1024x768@120 gives 60; 640x400@60 gives 70; sst1 512x384@100 gives 72, @60 the
  SST_ARCADE timing; sst1 800x600@120 gives 60; unknown resolutions refused) and an OPEN at 640x480@120 programming
  that entry's clock from Glide's PLL table; `test_glide_clocks` passes on the regenerated `voodoo_clocks.inc`.
- `tests/host/voodoo_binding_test.c`: the first QUERY through `CIUKI_DRM_VOODOO_TOKEN` reports 4 MiB / 2 TMUs /
  2+2 MiB before any session and logs `[voodoo] detect pci=121a:0002 dac=2 fbi=4MB tmus=2 tmu=2/2MB pid=41`;
  another process's QUERY reads nothing from the board; `nopat`: a CPU without PAT WC asks
  `mtrr_device_write_combining(0xd8000000, 8 MiB, 4 KiB)` before any alias is mapped, boot line
  `cache=uc+mtrr-wc8`; `nopat-refused`: `cache=uc`, the board still works.
- `tests/host/mtrr_test.c` `device_tests` (new; 13499 checks in the file, 0 failures): the Voodoo2 pairs in the SDM
  12.11.8 event order (IRQs off, CD set, WBINVD, PGE clear, MTRRs off, pair disable/base/mask x2, MTRRs on,
  WBINVD, CR3, CR0, CR4, IRQs restored), masks `0xFFF800800` (8 MiB) and `0xFFFFFF800` (4 KiB, UC), BIOS pair and
  PAT untouched, a repeated call writes nothing, a second device is refused; the Voodoo Graphics single 16 MiB
  pair; reuse of an exact pair (no write, or only the missing UC pair); refusals with nothing written: a BIOS UC
  pair over the PCI hole, an inexact overlapping pair, an E820 RAM descriptor inside, one free pair for two, no
  MTRR, no WC type, caches disabled, a misaligned request (left untried); one free pair still serves the 16 MiB
  request; beside the framebuffer's pair, and the framebuffer's later extension leaves the device pairs as they
  were.
- Kernel flags: `voodoo_owner.c`, `driver.c`, `voodoo_hw.c`, `core/mtrr.c` compile with `scripts/build_kernel.py`'s
  CFLAGS (`-Werror -Wframe-larger-than=4096`, no x87/SSE); `test_voodoo.py test_kernel_objects` finds no FPU
  mnemonic. Suites touching the changed kernel files pass: `test_lock_levels`, `test_kernel_boot_statics`,
  `test_worker_loops`, `test_kernel_latency` (16), `test_hardware_check`, `test_display_driver_model` (18).

Not covered: a real board, a real Pentium II without PAT (the MSR sequence is the framebuffer planner's, whose
hardware evidence is recorded in docs/design/framebuffer-write-combining.md).

### Mesa 6.2.1 fxMesa modules

`tests/host/test_voodoo_mesa.py`, 7 tests, OK in 66 s (2026-11-26 00:19-00:20 CET, `flock ... nice -n 19`):

- vendored: 320 files match `SHA256SUMS`/`UPSTREAM.json`; the 145 compiled units are vendored and none is adapted;
- core: 135 units for host `-m32` and PE; frontend: sst1/cvg x host/PE `-Werror`, exactly the 26 `cm_*` exports;
- modules: `ciukigl-voodoo1.dll` (2122240 bytes) and `ciukigl-voodoo2.dll` (2132480 bytes) link; exports 26
  `cm_*`; imports `msvcrt.dll` and `kernel32.dll` only;
- triangle (`tests/host/voodoo_mesa_test.c`, ASan+UBSan, LSan with three upstream-leak suppressions): Mesa 6.2.1
  fxMesa + Glide3x sst1/cvg client build + kernel owner/verifier + chip model, every GL call through `cm_get_proc`;
  `fullscreen`, `windowed`, `refused` on both chips PASS: clear, flat and smooth triangles (colour path
  `ZERO_OTHER | ADD_CLOCAL` and the stream's iterated colours: sst1 start colour and gradients, Voodoo2 packet-3
  vertex colours), textured triangle with exact RGB565 texels, swap shown by the board (fullscreen) or copied into
  the RAM framebuffer (windowed, refused relay), no refused stream, nothing outside the buffers, relay returned at
  `cm_destroy`;
- selection: the 13 WGL scenarios of `tests/host/voodoo_wgl_test.c`;
- Wine: both PE DLLs loaded by name under the host Wine (`tests/host/voodoo_mesa_pe_wine.c`) render one
  full-screen frame on the owner and the model: PASS, same GL strings.

GL strings: Voodoo Graphics `Mesa Glide v0.62 Voodoo Graphics`, Voodoo2 `Mesa Glide v0.62 Voodoo2`, both
`1.2 Mesa 6.2.1`, vendor `Brian Paul`; MAX_TEXTURE_SIZE 256; ARB_multitexture with 2 units on Voodoo2 only
(`build/codex/voodoo12-r3-glstrings.txt` holds the full extension lists and limits).

Not covered: a real board; exact colours of untextured pixels and the Y orientation in the model (the model does
not evaluate the colour combine unit, unpacked packet-3 colours or fbzMode's Y origin).

### LFB locks, glide2x.dll and glide3x.dll

Host evidence, 2026-11-26, worktree `wt/voodoo12`:

- `tests/host/test_voodoo_glide.py` exit 0, 7 tests:
  - sst1/cvg scenarios fullscreen, windowed, splash, **locks** and **env**;
  - Glide2x g2-sst1/g2-cvg session and splash;
  - PE compile of 4 builds;
  - 6 DLLs linked and their export and import tables checked.
- `tests/host/test_voodoo.py` exit 0.
- The `locks` scenario compares every pixel of the back and aux buffers with the expected image after each lock. It covers:
  - raw 555, 1555 RGBA, 888 ABGR, 8888 lower-left, 565+depth including a half-word store, 565 with word swap;
  - pipeline 565 additive lower-left (exactly the 22 stores made reach the pipeline);
  - pipeline 565 chroma-keyed, pipeline 8888 lower-left;
  - empty locks (no record);
  - the one refusal, and a same-buffer read+write lock pair;
  - on cvg, an 800x600 8888 lock.
- The `env` scenario checks that the environment beats the Glide key, which beats the Voodoo2 key, plus the refresh overrides before the OPEN and the registry gamma in the CLUT.
- Safety counters are 0 in every scenario.
- Not covered: running the front DLLs on CiukiOS, staging them into the image, any real board.

### Direct3D secondary adapter

Host evidence, 2026-11-26 (`build/codex/voodoo12-r3-d3d.md` section 3):
- `tests/host/test_voodoo_d3d.py` (ASan+UBSan and UBSan): 18 WGL scenarios on the production WGL front end (round 2's 13;
  `d3d-caps-first` now also probes the board as adapter 2 beside the primary, GL calls of both contexts reaching their
  own modules; `adapter2-query/-noboard/-disable/-refused/-first`), 6 authored-DirectDraw scenarios (enumeration A/W/ExA/
  ExW with and without a board, Voodoo Graphics strings, creation forwarded to Wine's DirectDraw with the GUID, no
  `wineddraw.dll`), and the patch's private entries/GUID/pin: PASS.
- `tests/host/test_mesa_wgl.py`: PASS. `tests/host/win32/ddraw/test_ddraw.py`: 34 OK. Gallium module-selection
  light scenarios: PASS.
- Wine 9 lane: patch applies with `--fuzz=0` on the pristine inputs; two identical builds; `config/wine9-d3d.json`
  re-recorded (patch `a2529ad5…`, wined3d.dll `f38dd3d0…`, ddraw.dll `44cf0ac4…`); recipe/integration tests 10 OK, 1
  pre-existing failure; native fixture (Savage) D3D7/8/9 acceptance and GL-refused fallback PASS without a board once
  the pre-existing `glDrawElementsBaseVertex` capability-guard failure (also at HEAD) is set aside locally.
- Not measured: WineD3D running on the board (32-bit fixture or hardware needed).

### Display Properties page

- `tests/host/voodoo_settings_test.c` (`test_voodoo_page.py test_settings`): `apps/control/voodoo_settings.inc` on
  an in-memory HKLM answering the W32R exchange: defaults on an empty machine (no key created by a read); a save
  read back as Glide reads it (Glide key, then Voodoo2 key, REG_DWORD as text): `SSTV2_REFRESH_640x480` "85",
  `SSTV2_REFRESH_640x400` "70", gamma "1.70" in both keys, `FX_GLIDE_SWAPINTERVAL` REG_DWORD 0 in the Glide key,
  `MESA_GLX_FX` "window"; types REG_SZ/REG_DWORD as the README lists; defaults remove the values; Glide's order on
  load (Glide key over the Voodoo2 key, unknown rates are the mode's base rate); a save removes the Voodoo2 key's
  copies; a refused CREATE (non-administrator) gives `-EACCES` and changes nothing.
- `tests/host/desktop/voodoo_page_test.c` (`test_voodoo_page.py test_tab`, production Control Panel and toolkit):
  Display Properties has five tabs with a board ("3Dfx Voodoo2"; "3Dfx Voodoo Graphics" for 121a:0001) and four
  without (the fifth cannot be selected); nothing is read until the tab opens; an earlier 800x600 rate is shown;
  edits enable Apply; Apply writes the Glide and D3D keys (as above); a refused write keeps the values unsaved,
  shows "Only administrators can change the 3D board settings." and OK stays on the sheet; the fx-tabnav keyboard
  walk passes on both rendered frames.
- `ciuki-cc -O2 -Wall -Wextra -Werror` on `apps/control/app.c`, `main.c`, `display.c`: exit 0. `scripts/l10n.py check
  --domain control`: complete (17 new Italian strings); `apps/control/setting_search.py --check`: the page's strings
  are in the bilingual search index under Display.

Not covered: the page on the desktop of an image (no image built in this lane); the effect of the Direct3D key's
values (CiukiOS's Direct3D path reads the Glide key, see the D3D section).

## Round 4 (2026-11-26)

Host evidence only (no board, no QEMU model, no image built). Merged head: `wt/voodoo12` + `wt/beta-img53L`
(`d22902d89`, merged without commit). Suites ran one at a time under `flock build/host/voodoo12.lock nice -n 19`; the
final runs were 10:01-10:15 CET.

### Kernel: the board kept initialised (item 8)

- `voodoo_test.c` scenario `kept` (both chips): one bring-up for three fullscreen sessions (no second NAND/NOR
  measurement on Voodoo2, no second initvg VCLK disable on Voodoo Graphics); texture memory zero at every OPEN; the
  monitor sensed again per session; after each close the command FIFO is off, the video output off and blanked, DRAM
  refresh on, initEnable not 0. Standby during a fullscreen session: monitor back first, session LOST, one
  `sst1InitShutdown` (refresh off, initEnable 0), later calls touch nothing, QUERY answers from the kept detection, the
  next OPEN brings the board up again. Terminal shutdown: one more shutdown, OPEN then refused with -ENODEV without a
  board access, a second power-down does nothing; a never-used board is not touched.
- Scenarios `relay`, `fault`, `query` updated: the detection leaves the board initialised; a fault re-initialises; a
  refused mode (1024x768 on 4 MiB) keeps the board initialised.
- `voodoo_binding_test.c`: boot line `kept=until-shutdown`; no second bring-up between QUERY and OPEN; process exit
  keeps the board initialised; `voodoo_power_down(false)` logs `[voodoo] power standby pid=0 shutdown=1 result=0` with
  no stage record; a busy lock past the deadline logs `result=busy` and the holder gives the relay back;
  `voodoo_power_down(true)` records stage `voodoo` and `shutdown=1`; OPEN afterwards -19.
- `test_voodoo.py test_binding_hooks`: the weak hook in `core/power_quiesce.c`, called after the DOS display owner and
  the display stop in the terminal sequence, before the network in the forced path, before the network suspend in
  standby; `voodoo_owner_close` no longer calls `voodoo_board_shutdown`.
- `power_sleep_test.c` and `power_runtime_test.c` (they compile `power_quiesce.c` without the driver): PASS, stage
  lists unchanged; `test_shutdown_layout.py`: OK.

### Glide window copy, Display page settings for OpenGL, exact colours (items 3, 4, 7)

- Glide (`voodoo_glide_window_test.c`, `test_voodoo_glide.py test_6_window_copy`): scenarios `refused`, `revoke` and
  `deactivate` on the four builds (Glide3x/Glide2x sst1/cvg); each copy compared pixel for pixel with the front buffer;
  the wrappers' export RVAs equal the map addresses of `cg_window_*`.
- OpenGL (`voodoo_mesa_registry_test.c`, `test_voodoo_mesa.py test_8_registry`, real Mesa 6.2.1 + Glide + kernel owner
  + model): Voodoo2 with the page's Glide-key values opens at 75 Hz with the gamma table of `gamma.c` per channel and no
  vSync; defaults 60 Hz, 1.3, vSync; Glide key before the Voodoo2 key, environment before both; no reader gives the
  round-3 behaviour; Voodoo Graphics never calls the reader (upstream sst1 has none).
- Colours (`voodoo_model.h` pixel pipeline): kernel triangle_cvg (colour1 `0xf800`, packet-3 float Gouraud plane with a
  hand pixel, Y-origin flip about row 479) and triangle_sst1 (float flat `0xffe0`, fixed-point Gouraud hand pixel
  (304,210) = `0x4285`, ftriangleCMD flip); Glide sst1/cvg (Gouraud plane, lower-left origin, 8x8 texture texel by
  texel); Mesa fxMesa both chips (flat `0x07e0`, dithered smooth plane with GL (500,150) = screen (500,329) =
  `0x8286`, quadrant texture in screen orientation, windowed copy top-down). Mutating the model (Y flip, sub-pixel
  adjust, dither switch) makes the kernel triangle scenarios fail.

### Direct3D strings (item 5)

- `voodoo_d3d_ddraw_test.c`: the enumeration reports `{472BEA00-40DF-11D1-A9DF-006097C2EDB2}`, "Voodoo2 DirectX 7
  Driver", "3dfxV2" for a Voodoo2 and `{3A0CFD01-9320-11cf-ACA1-00A02413C2E2}`, "3dfx DirectX Driver", "mm3dfx" for a
  Voodoo Graphics (A/W, Ex flags 0/4/5); the present board's GUID reaches Wine's DirectDraw, the other chip's GUID is
  refused with `DDERR_INVALIDDIRECTDRAWGUID` before Wine; one board QUERY per creation.
- `test_voodoo_d3d.py test_3_patch`: the GUID bytes of the authored DirectDraw, the Wine patch and the kit INFs are
  equal; the strings are in both; no "3D Accelerator" string is left in the patch.
- Wine 9 lane: two builds (106 s each) with identical PEs, `--record`, `--cached` adopts them; `config/wine9-d3d.json`:
  patch `20f38829f4c81b7384bdf672fcb59db443aaebc622745f4d33311bfea4f38eb1`, ddraw.dll `cd4c66dc...1ccd`, wined3d.dll
  `5819f64b...8ea5`, d3d8/d3d9 unchanged.

### Image payload (inclusion)

- `test_voodoo_image.py`: the recipe builds the eight DLLs from the repository; imports within the allowed sets and every
  imported name present in CiukiOS's Win32 layer (sdk/win32 sources, ntdll forwarders, Wine 10.0 msvcrt exports); a
  second build in another folder gives identical bytes; a rebuild in the same folder is accepted from the cache;
  `stage()` names the eight `/WINDOWS/SYSTEM/` paths and refuses a changed DLL; `apps/build_apps.py` and
  `scripts/build_image.py` call the recipe; the names are the ones opengl32 and the front DLLs load; the release
  inventory, the CD source tree and the credits (document and About data) carry Mesa 6.2.1.
- Sizes: modules 2 122 752 / 2 132 480 bytes; per-chip Glide 235 008-274 432; fronts 13 824 / 10 752.

### Results

| # | Command | Exit | Result |
| --- | --- | --- | --- |
| 1 | `python3 -B tests/host/test_voodoo.py` | 0 | 6 tests OK (scenarios incl. `kept`, binding incl. power hook, hooks, clocks, vendored bytes) |
| 2 | `python3 -B tests/host/test_voodoo_glide.py` | 0 | 8 tests OK (incl. window copy) |
| 3 | `python3 -B tests/host/test_voodoo_mesa.py` | 0 | 8 tests OK (incl. exact colours, registry, PE under Wine) |
| 4 | `python3 -B tests/host/test_voodoo_page.py` | 0 | 2 tests OK |
| 5 | `python3 -B tests/host/test_voodoo_d3d.py` | 0 | 3 tests OK; patch pinned |
| 6 | `python3 -B tests/host/test_voodoo_image.py` | 0 | 6 tests OK |
| 7 | `python3 -B tests/host/test_mesa_wgl.py` | 0 | Savage WGL suite PASS |
| 8 | `python3 -B -m unittest tests.host.win32.ddraw.test_ddraw` | 0 | 34 tests OK |
| 9 | `clang ... tests/host/mtrr_test.c` (merged file) | 0 | 13540 checks PASS |
| 10 | `power_sleep_test.c`, `power_runtime_test.c` (host_kernel_tests.sh flags); `test_shutdown_layout.py` | 0, 0, 0 | PASS; OK |
| 11 | kernel CFLAGS of `scripts/build_kernel.py` on `voodoo_{hw,owner,verify}.c`, `driver.c`, `core/power_quiesce.c`, `core/mtrr.c` | 0 ×6 | freestanding i686, `-Werror -Wframe-larger-than=4096` |
| 12 | `scripts/native_layout_inventory.py --check-classes` | 1 | no unclassified or stale hit of this lane; 117 unclassified and 42 stale of other lanes (pre-existing on the merged head) |
| 13 | `tests/host/test_credits.py`; `tests/host/test_release_beta.py` | 1; 1 | the same failures as the merged index versions (Cirrus/nv/xddx rows and unclassified imports of other lanes); none from this lane |
| 14 | `scripts/hwledger.py generate --check`; `tests/host/test_hwledger.py` | 1; 1 | the same errors and 9 failures with the merged index `hwledger.py` (cirrus, intel2d gen3, trident IDs in no family); `config/hardware-support.json` not regenerated |
| 15 | `tests.host.win32.d3d9.test_recipe`, `test_integration` | 1 | 1 failure recorded in round 3 (`wine_d3d` string absent from `build_image.py` at HEAD) |

Not run: the whole `scripts/test/host_kernel_tests.sh`; QEMU; an image build; any board.

## fx-tdfxfin Part 10: copied individual accesses and paired origins

The private aligned LFB access endpoint runs through the production copied
add-in control route and its existing board reservation. It preserves
individual admitted stores, including repeated additive stores and mixed
16/32-bit overlap. Loads retain the read selector/swizzle controls and
select the owned die for the physical row. The 16-bit copied load uses an
aligned 32-bit device read plus extraction; it is not evidence of an exact
16-bit bus transaction or of CPU pointer-instruction interception.

The paired fixtures exposed the original per-die origin difference. OPEN
now captures both protected origins; record/packet verification checks
participating physical rows after origin subtraction. Native fixtures
cover both chip families, both actual Glide client generations, reversed
rows, monitor-selected physical masters, malformed/foreign requests and
bounded hung-read loss. The model's raw read-origin and swizzle controls
now follow the vendor specification. Sources and decisions are in the
Part 10 sections of [the family contract](../design/f7-family-3dfx-voodoo.md)
and [the port record](../design/tdfx-ddx-port.md).

The sequential host invocation below passed (12 tests, two i386 skips;
the scenario test includes the new individual-access cases):

```bash
env ASAN_OPTIONS=detect_leaks=0 CIUKI_SKIP_H1=1 CIUKI_SKIP_I386=1 CIUKI_DDX_NATIVE_ONLY=1 CIUKI_FSLIFE_FAMILIES=tdfx timeout 900 nice -n 19 python3 -B tests/host/test_voodoo.py
```

The complete Part 10 verification table and exact external reruns are in
`build/codex/tdfxfin-report.md`. Returned-pointer instruction interception,
explicit GL/WGL multisampling and inherited active VSA storage adoption
remain code obligations. Native results do not establish original i386
execution, H1, normal LeakSanitizer, an image or physical qualification.

## fx-tdfxfin Part 11: trapped returned-pointer LFB accesses

Native and i386 host evidence only. The differential test
`tests/host/test_user_trap.py` runs 92 instruction cases on the host CPU
and through `user_trap_execute` (via a SIGSEGV harness that converts the
signal frame into a trap frame) and compares registers, defined flags,
the FXSAVE image, memory and operand widths; it also compiles the kernel
objects with the canonical flags and runs the module audit. The Glide2x
and Glide3x sst1/cvg sessions and the Mesa 6.2.1 triangle/registry suites
now reach the LFB only through trapped pointer instructions (fullscreen,
windowed, triple, locks, region reads); the binding fixture covers trap
registration, fault dispatch, foreign processes and refusals. The
suites below ran without CIUKI_SKIP_I386, CIUKI_SKIP_H1 or disabled leak
detection:

```bash
nice -n 19 timeout 900 python3 tests/host/test_user_trap.py
nice -n 19 timeout 900 python3 tests/host/test_voodoo.py
nice -n 19 timeout 900 python3 tests/host/test_voodoo_glide.py
nice -n 19 timeout 900 python3 tests/host/test_voodoo_mesa.py
```

The complete verification table is in `build/codex/tdfxfin-report.md`.
These results do not establish an image, QEMU or physical qualification.

## fx-tdfxfin Part 12: every trapped instruction form

Native and i386 host evidence only, image SHA-256 not applicable (no image
was built). `tests/host/test_user_trap.py` now runs 267 differential cases:
139 forms go through the single-step executor (MMX/SSE to SSE4.2, SSE4a,
AES, PCLMULQDQ, SHA, GFNI, MOVBE, CRC32, ADX, VEX BMI1/BMI2, far CALL/JMP
m16:16 and m16:32, VERR/VERW/LAR/LSL, ARPL) with registers, flags, the
FXSAVE image, memory, vector and operand log equal to the processor's; data
breakpoints (perf_event hardware breakpoint natively), TF, #AC, a non-flat
LDT DS, the copy's own #GP/#XM and the return-path hide/show are compared
too; the XSAVE family raises #UD with CR4.OSXSAVE reported clear; the
copies of 3DNow! and MOVDIRI (absent on the host, AMD Zen 4) are unit
checked; `arch_user_step` (cut from `proc/thread.c`) runs against an
address-space double. The binding fixture covers the `user_step` dispatch.
The Glide, Mesa, tdfx and kmod suites listed in the report pass with H1
executed, including `test_mesa_tdfx_wgl.py --sli`, whose shared SLI
fixture now checks each session's texture against its own layout.

```bash
nice -n 19 timeout 900 python3 tests/host/test_user_trap.py
nice -n 19 timeout 900 python3 tests/host/test_voodoo.py
nice -n 19 timeout 900 python3 tests/host/test_mesa_tdfx_wgl.py --sli
```

The complete verification table is in `build/codex/tdfxfin-report.md`.
These results do not establish an image, QEMU or physical qualification.

## Round 5 (2026-11-26)

Directive section "Round 5". Design record: `docs/design/f7-family-3dfx-voodoo.md` "fx-voodoo12 round 5". Host evidence
only; no QEMU, image or board.

### Board lifecycle and standby (item 1)

- `voodoo_test.c` `lifecycle` (replaces `kept`), both chips: the first QUERY detects and shuts the board down
  (bring-ups 1, shutdowns 1); three sessions each bring the board up again (Voodoo2: the NAND/NOR measurement runs again;
  Voodoo Graphics: initvg's VCLK disable), clear texture memory, and shut it down at CLOSE (command FIFO off, video reset
  and blanked, DRAM refresh off, initEnable 0); a terminal power-down during a session gives the monitor back first,
  ends the session LOST and shuts the board down; nothing opens afterwards. `relay`, `fault` and `query` follow the same
  rule (crash close, refused mode, detection).
- `voodoo_binding_test.c`: boot line `bringup=per-program shutdown=per-program`; the detection and every process exit
  leave initEnable 0; no standby hook; the terminal hook ends a session whose process is still there, then the process
  exit closes it.
- `test_voodoo.py` checks that `power_devices_suspend` names no Voodoo function, the terminal sequences call
  `voodoo_power_down()`, and close/exit run `shut_down` after the monitor goes back.
- Standby evidence: both kits' `FXMEMMAP.VXD` control procedures handle only Sys_Dynamic_Device_Init/Exit and
  W32_DeviceIoControl (disassembly of LE object 1 at 0x16c); no power handling elsewhere in the kits or in Glide.

### System File Checker (item 3)

`test_voodoo_image.py` `test_4_system_file_checker_baseline`: the eight built DLLs staged through `build_image.py`
`stage_sfc` give eight `SFC.LST` lines with their SHA-256 and size; a non-system file is not listed; `sfc.c` exempts no
Glide name. `sysrecovery_test.c` (unchanged) covers the changed-file report, Update verification information and Restore.

### Voodoo Graphics settings through GLIDEENV.BAT (item 4)

- `voodoo_settings_test.c`: no file gives Glide's defaults; the page's write is exactly 3DFXPS.DLL's lines
  (`SET SST_RGAMMA=2.0` ... `SET SST_SCREENREFRESH=72`, `SET FX_GLIDE_SWAPINTERVAL=0`, CRLF); read back as Glide sst1
  reads it (unknown rate 60 Hz, `SST_GAMMA` for every channel, lower-case `set`); applied to an environment through
  `glideenv.h` (a name the program has keeps its value); defaults write only the swap interval; tenths rounding;
  MESA_GLX_FX alone in the registry; refused registry or file write.
- `voodoo_glideenv_test.c`, linked with the Glide3x and Glide2x sst1 client builds (`test_voodoo_page.py`
  `test_glideenv_loader`): `cm_voodoo_glide_glideenv` sets the SST_/FX_ names with the last value and ignores REM, `@echo`,
  labels, `SETX`, other names, empty values and inherited names; a file over 4096 bytes or no file sets nothing; the
  default `%windir%\GLIDEENV.BAT` is read once per process.
- `desktop/voodoo_page_test.c` (production Control Panel): on a Voodoo Graphics board the tab has no resolution combo
  and no Direct3D vsync, the rate combo has six entries and shows the file's 75 Hz, gamma 1.70; editing 85 Hz, gamma 2.0
  (a 2.03 slider value rounded to tenths) and vsync off then Apply writes the exact file and MESA_GLX_FX; three frames
  rendered (`control-display-voodoo1` checked by eye: one "All resolutions" rate, the gamma slider, one vsync line).
- `scripts/win32/voodoo.py` builds the eight DLLs with the new code; every import (`_putenv`, `fopen`...) exists in
  CiukiOS's Win32 layer (`test_voodoo_image.py` `test_1`).

### DirectDraw GUIDs (item 2)

`test_voodoo_d3d.py` (5 tests, also with `--ubsan`): `test_4_wine_guid` (36 checks: NULL, `DDCREATE_*` and the primary
GUID to the primary; the present kit GUID to the board; the other kit GUID, unknown GUIDs, another board identity, an
unreadable identifier refused) and `test_5_wine_initialize` (273 checks of `IDirectDraw7::Initialize` on the patch's
real functions against a stub wined3d counting devices and stateblocks: refusals leave the object uninitialised,
same-adapter GUIDs mark it initialised, the board GUID moves a class-factory object to the board without leaks, a used
object refuses the move, `DirectDrawCreate` objects answer `DDERR_ALREADYINITIALIZED`). Patch `f12f8fc9...` applies with
`--fuzz=0`; two Wine 9 builds identical; `config/wine9-d3d.json` re-recorded (ddraw `8ea0371b...`).

### Chip model (item 6)

`voodoo_model_test.c` (both chips; `test_voodoo_glide.py` `test_7_model`), the Glide `pipeline` scenario and fxMesa's
fog/mipmap checks pass with exact values; Glide's splash leaves 0 unmodelled pixels on both chips; ten model mutations
are each detected. The kernel's restore of the clock-delay check's chroma registers is checked in `lifecycle` (a copy
of `voodoo_hw.c` without it fails the check three times).

### Results

| # | Command (`LOCK` = `flock build/host/voodoo12.lock nice -n 19`) | Exit | Result |
| --- | --- | --- | --- |
| 1 | `LOCK python3 -B tests/host/test_voodoo.py` | 0 | 6 tests OK (scenarios incl. `lifecycle`) |
| 2 | `LOCK python3 -B tests/host/test_voodoo_glide.py` | 0 | 9 tests OK (incl. `pipeline`, `test_7_model`) |
| 3 | `LOCK python3 -B tests/host/test_voodoo_mesa.py` | 0 | 8 tests OK (incl. fog/mipmap, PE modules under Wine) |
| 4 | `LOCK python3 -B tests/host/test_voodoo_page.py` | 0 | 3 tests OK (settings, glideenv loader ×2 builds, tab) |
| 5 | `LOCK python3 -B tests/host/test_voodoo_image.py` | 0 | 7 tests OK (incl. SFC baseline) |
| 6 | `LOCK python3 -B tests/host/test_voodoo_d3d.py` (and `--ubsan`) | 0 | 5 tests OK |
| 7 | `LOCK python3 -B -m unittest tests.host.win32.ddraw.test_ddraw`; `LOCK python3 -B tests/host/test_mesa_wgl.py` | 0; 0 | 34 tests OK; Savage WGL PASS |
| 8 | `power_runtime_test.c`, `power_sleep_test.c` (host_kernel_tests.sh flags); `LOCK python3 -B tests/host/test_shutdown_layout.py` | 0, 0; 0 | PASS; OK |
| 9 | `scripts/hwledger.py check`; `generate --check`; `LOCK python3 -B tests/host/test_hwledger.py` | 0; 0; 0 | 103 families; current; 14 OK |
| 10 | kernel CFLAGS of `scripts/build_kernel.py` on `voodoo_{hw,owner,verify}.c`, `driver.c`, `core/power_quiesce.c` | 0 ×5 | freestanding i686, `-Werror -Wframe-larger-than=4096` |
| 11 | `ciuki-cc -O2 -Wall -Wextra -Werror ...` on `apps/control/{app,main,display}.c` | 0 ×3 | `app.c` includes the page and settings |
| 12 | `scripts/l10n.py check --domain control`; `apps/control/setting_search.py --check` | 0; 0 | 2215 strings; index current |
| 13 | `scripts/native_layout_inventory.py --check-classes` | 1 | no unclassified or stale hit of this lane; one unclassified line of the merged fx-irqstall lane (`src/kernel/drivers/audioroute/native.c:275`) |
| 14 | `tests.host.win32.d3d9.test_recipe`, `test_integration` | 1 | the single failure recorded since round 3 (`wine_d3d` string absent from `build_image.py`) |

Not run: the whole `scripts/test/host_kernel_tests.sh`; QEMU; an image build; any board.
