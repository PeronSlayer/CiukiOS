# fx-trust-hw: the owner's driver method applied to every driver

- **Date:** 2026-11-10. **Directive:** `docs/directives/fx-trust-hw.md`.
- **Base:** `wt/beta-img34it` at `160827ccf` (Savage pattern: `3c36576cc`, `49b5d935c`,
  `604012ec5`, `aac7735a4`, `160827ccf`).
- **Owner decision 2026-11-10** (AGENTS.md "Driver method", dev diary 2026-11-10-02): a device
  is enabled when functional tests pass and real faults are detected and contained; a
  pixel-by-pixel or bit-exact comparison with a software model is a diagnostic, never a gate.
  Driver sequences are copied from working drivers with source and version recorded.
- Evidence level: host tests only. Nothing here is QEMU or hardware evidence.

## What counts as an oracle gate, what stays a functional test

| Kind | Decision |
| --- | --- |
| Comparison of hardware output with the scalar render3d model at full size (Q2), the precision/sampling probe (Q3), the combiner/alpha/blend trials derived from it, and the admission envelopes that existed only to keep that model exact (1/16- or 1/4-pixel vertex grid, W range and 4x ratio, D16 plane span, mip-gradient bound, uniform colour under varying W) | **Converted:** diagnostics unless `<driver>_precision_gate` is set |
| The 64x64 minimum (Q1) that proves the engine draws, depth-tests, copies, keeps its guards and restores | **Kept** (lead's Savage decision 2026-11-10: the minimum is the functional test) |
| Hardware against hardware: the engine's own copy of its pixels (`a[i]!=copy[i]`) | **Kept**, also without the gate |
| Guard words, hang/timeout of the engine, FIFO stall, dead MMIO, failed restore, failed 2D self-check after a 3D job, ownership loss | **Kept** (real faults; quarantine and markers unchanged) |
| 2D engine self-checks (solid fill/copy of a known pattern compared exactly: radeon2d, neomagic, s3legacy, tdfx, intel2d, mach64 `check_2d`, savage2d) | **Kept**: a ROP fill/copy has one exact result on every chip; a difference means the engine did not execute. Not a model of sampling or rounding |
| Register readbacks of driver-written control registers (cursor, ring tail, GTT, Savage CR3F) | **Kept**: "the device answers" |
| DOS full-screen VGA register readback against the guest model (`vga_hardware_verify`) | **Converted** (see below) |
| Maestro DMA clock measurement window | **Converted** to the Linux es1968 behaviour |

## Inventory (file:line in this worktree after the change)

Line numbers are those of the converted code (the gate decision).

### GPU 3D owners

| Driver | Gate (file:line) | Compared | Disabled before | Windows 98 / Linux equivalent | Now |
| --- | --- | --- | --- | --- | --- |
| Matrox G200/G400 | `matrox/matrox3d.c:1042` fullsize_compare (decisions `:1058`, `:1064`, `:1071`); `:1246` precision_probe; `:77` 1/16 grid in `matrox3d_setup` | Q2 reference pixels (+-2 channel, +-1 D16, coverage), Q3 23-phase sampling, vertex grid | perspective, textures >64, blend factors beyond INV_SRC_ALPHA, every off-grid draw | Mesa 7.11 `mga` DRI driver and the Matrox Windows 98 ICD: no readback qualification | `matrox3d_precision_gate` (off) |
| ATI Radeon R100/R200 | `radeon2d/radeon3d.c:911` compare (`:927`, `:933`, `:940`); `:353` grid; `:364` W range; `:374` mip gradient; `:1105` precision | same | perspective, any off-grid vertex (unconditional), W ratio, mip draws | Mesa `radeon`/`r200`, X.Org `radeon_exa_render.c`: none | `radeon3d_precision_gate` |
| ATI Mach64 | `mach64/mach64_3d.c:953` fullsize_compare (`:969`, `:975`, `:982`); `:1176` precision/alpha/blend phases; `:71` grid in `mach64_3d_triangle`; `:257` grid in validate; `:196` W range (`perspective_admission`); `:213` D16 span (`depth_admission`) | Q2 pixels, Q3 precision/alpha/blend phases, 1/4-pixel grid, W range, D16 plane span | **whole 3D** on a Q2 mismatch (quarantine), perspective/alpha/blend, 85-89 % of GL draws off the grid (design doc f7-family-ati-mach64.md:435) | Mesa 7.11 `mach64` (truncates with SUBPIXEL bias): none | `mach64_3d_precision_gate` |
| SiS 300 | `sis/sis3d.c:701` fullsize_compare (`:717`, `:723`, `:730`); `:917` precision; `:200` grid/W block; `:210` mip gradient | Q2, Q3, grid, W, mip | **whole 3D** (precision refusal set `e`, quarantine, `qualified()` requires perspective) | Mesa `sis` DRI: none | `sis3d_precision_gate` |
| VMware SVGA 3D | `vmwaresvga/vmwaresvga3d.c:1017` fullsize_compare (`:1033`, `:1039`, `:1046`; also decides `combiner_trials`); `:1255` precision; `:387` grid/W/uniform-colour block; `:404` mip gradient | Q2, Q3, per-combiner trials, uniform colour under varying W | **whole 3D** (owner requires fullsize), combiners | Mesa `svga` trusts the SVGA3D caps | `vmsvga3d_precision_gate` |
| VIA UniChrome | `unichrome/unichrome3d_probe.c:247` `compare()` (`:253`), `:368` filter-level count, `:404` Q3 in `uc3d_probe`; `unichrome3d_owner.c:398` Q3; `unichrome3d_backend.c:281` grid, `:287` W, `:291` mip | Q2/Q3 pixels with witness search, >=32 filter levels | **whole 3D** (`mode_target` needs perspective) | Mesa `unichrome`, OpenChrome: none | `uc3d_precision_gate` |
| Intel i830-class | `intel2d/intel3d_probe.c:174` `compare()` (`:179`), `:277` end of the precision phase; `intel3d.c:143` D16 span | Q2/Q3 pixels | Q2: 3D; Q3: **texturing never admitted** (precision phase always refused by design) | Mesa `i830`/`i915`: none | `intel3d_precision_gate`; a clean Q3 run admits texturing |
| Intel i810 | `i810/i8103d_probe.c:45` `compare()`, `:172` call; `i8103d_runtime.c:35` grid | full-mode pixels (+-1 RGB565/D16), grid | whole 3D | Mesa `i810`: none | `i8103d_precision_gate` |
| S3 ViRGE (candidate) | `s3virge/virge3d_probe.c:86` `compare_result()` (`:99`) | Q2/Q3 pixels (exact D16) | whole 3D | Mesa `s3v`, Windows 98 S3D: none | `virge3d_precision_gate` |
| 3dfx Voodoo3/VSA-100 | `tdfx/tdfx3d_probe.c:45` `compare()`, `:141` call; `tdfx3d_experiment.c:181` grid | Q2/Q3 pixels, grid | whole 3D, off-grid draws | Glide 3, Mesa `tdfx`: none | `tdfx3d_precision_gate`; vertices snapped to 12.4 |
| ATI Rage 128 | `rage128/rage3d.c:281` | inert backend (never qualified) | n/a | — | nothing to convert |
| S3 Savage | done by the lead | | | | leftovers below |

### Other areas

| Area | Finding | Decision |
| --- | --- | --- |
| Audio: ESS Maestro 1/2/2E | `drivers/maestro.c:267` `maestro_measure_clock` (`:281`, `:288`): a measured APU clock outside 40000..50000 Hz returned `-EIO`, a sleep outside 50..100 ms returned `-ETIMEDOUT`; both refused the device | Linux v6.12 `sound/pci/es1968.c` `es1968_measure_clock()` returns `void`: it rescales only inside 40000..50000 and otherwise keeps 48000 Hz; probe continues. Converted with `maestro_clock_gate` (off); a DMA position that never moved still refuses (real fault). Documented defect: fixed |
| Audio: other PCI codecs (AC97, EMU10K1, ES137x, VIA82xx, YMF, CMI, ALI, SB16) | `audio/backend.c:263` `audio_dma_prove`: the DMA position must move within 500 ms | functional (the device transfers); kept. AC97 VRA falls back to 48 kHz already |
| NIC (e100, e1000, 3c90x, RTL8139, Tulip, PCnet, Rhine, NE2000) | no comparison gates found (no EEPROM checksum refusal, no loopback data compare) | none |
| ATA | `drivers/ata.c:959` `verify_udma`: after SET FEATURES the IDENTIFY words 10-19, 23-46, 60-61 and 100-103 must match and word 88 must report the selected UDMA mode | device-reported state, not a software model: kept. Differences from Linux recorded below |
| USB (UHCI/OHCI/EHCI) | `usb_core.c:271` mask readback is fatal (register answer) | kept |
| Display mode setting | `trident/driver.c:257`, `unichrome/engine.c:293`, `riva128/driver.c:210` compare firmware-reported state with registers before taking ownership | detection consistency, not a model oracle; kept |
| DOS VGA full screen | `vm/dosvm_fullscreen.c:777` entry: `vga_hardware_verify()` (`vm/vga_hardware.c:439`, decision `:427`) compares CRTC/attribute registers at full 8 bits with the guest model; any difference refused full screen (`vga-readback`) | Windows 98 VDD and Linux vgacon program the VGA without read-verification; SVGA chips define reserved and extension bits their own way. Converted: `vga_readback_gate` (off), `vga_hardware_verify_decide()`; two real faults still refuse: a floating bus (3CCh and 3C4h both FFh) and a display the adapter keeps off (SR00 reset bits or SR01 Screen Off differing from the model: the f3-26 "stuck blank" case, a black screen). The Savage native-mode restore check (`supersavage_mode.c:381`) restores our own desktop state and stays a functional check |
| fbdev boot fixtures (`drivers/fbdev_probe.c`) | software-only probe records | none |

## Pattern of each conversion

1. `bool <driver>_precision_gate;` defined in the backend, declared in its header, off by default.
2. Full-size compare: copy against colour (hardware against hardware) always decides; reference
   differences refuse only under the gate, otherwise `oracle_mismatches` counts them and the first
   one goes to `expected`/`actual`; maxima stay in `max_channel_error`/`max_depth_error`.
3. Precision probe runs only under the gate; without it perspective (and Mach64 alpha/blend,
   Intel texturing) is admitted once the full-size scenes ran without a fault.
4. Admission envelopes kept only for the oracle are evaluated only under the gate. Encoders that
   need a fixed-point position (Matrox 1/16 `>>12`, Mach64 14.2 `>>14`, Voodoo 12.4 `/4096`) snap
   an off-grid vertex by truncation; the floating-point encoders (Radeon, SiS, SVGA3D, UniChrome,
   i810) take any position.
5. Owner logs carry `oracle=gate|diagnostic oracle_mismatches=N` and `precision result=not_gated`.
6. Tolerances: no new numeric tolerance was introduced; the reference comparison is simply not a
   gate. The Savage D24 tolerance (2^16) remains the lead's.

## Sequence differences against working drivers (not changed here)

| Driver | Ours | Working driver | Source | Action |
| --- | --- | --- | --- | --- |
| Matrox | mip draws whose conservative LOD bound exceeds the chain are refused (`mip_admissible`) | Mesa programs `mapnb`; the chip clamps the LOD at the last level | Mesa 7.11 `mga_texstate.c:186-190`, `mgaregs.h:1145` (design doc f7-family-matrox-g.md:248-254) | later lane |
| Mach64 | off-grid positions truncated to 1/4 pixel | Mesa adds `SUBPIXEL_X=0.0125`, `SUBPIXEL_Y=0.15` before truncation | Mesa 7.11 `mach64_context.h:116-122`, `mach64_state.c:624-640` (design doc :160-161) | later lane |
| Mach64 | mip filters refused | open decision | design doc f7-family-ati-mach64.md:315, :432-435 | later lane |
| 3dfx | a zero-area triangle returns `-EOPNOTSUPP`; with `whole_context_fallback` the whole context goes to software | Glide/Mesa cull degenerate triangles | `tdfx3d_experiment.c` `triangle()`; Mesa 7.11 `tdfx_tris.c` | later lane (a zero-area triangle covers no sample, so emitting nothing is exact) |
| 3dfx | W ratio above 4x refused in the encoder (14-bit relative W) | Glide takes floating 1/W | `tdfx3d_experiment.c` `triangle()` | later lane |
| ATA | word 88 must report the selected UDMA mode; firmware revision (words 23-26) must not change | libata revalidates class, model, serial (`ata_dev_same_device`) and capacity (`ata_dev_revalidate`); it does not check word 88 | Linux v6.12 `drivers/ata/libata-core.c` | recorded |
| 2D engines | exact fill/copy self-check at owner start | X.Org XAA/EXA and the Windows 98 display drivers have no self-check | — | kept (functional) |
| Savage | targets trusted only for 640x480, 1024x768, 800x600 (`savage3d_owner.c` `select_target`) | Mesa savage renders at any mode | — | proposal: without the gate trust any mode whose attachments fit the heap |
| Matrox, Radeon, SiS, SVGA3D, Mach64 | full-size qualification only at the boot mode; a game's mode change has no target | — | owners' `fullsize_diagnostic` | proposal: the Savage target list |

## AUTO refusal: whole-context software fallback (report only)

- Kernel: `render3d.c:453` latches a context to software for good when a backend with
  `whole_context_fallback=true` refuses one AUTO state. Backends with the latch: Mach64
  (`mach64_3d.c:699`), ViRGE (`virge3d.c:380`), SiS (`sis3d.c:570`), tdfx (`tdfx3d_backend.c:110`),
  UniChrome (`unichrome3d_backend.c:642`), SVGA3D (`vmwaresvga3d.c:874`). Savage, Matrox, Radeon,
  Intel and i810 already take software per job (`job.software`, attachments synchronised).
- opengl32: `sdk/win32/opengl32/backend.c:417` `accept()<0` (any state `gl_hw_encode` cannot express:
  fog, a blend factor, filter or combiner outside the caps, a texture above `max_texture_size`, a
  6-bit alpha reference, `encode.h` `gl_hw_encode`) and `:420` (batch room) call `refuse()`, which
  calls `lose(c,1)`: `hardware_failed=1` (`internal.h:63`, "Permanent for this HGLRC") and
  `gl_hw_probe` never admits the context again (`backend.c:259`). One fog pass or one large
  texture retires the whole game to software (T23 a442412b: Quake III, 0 triangles drawn).
- Windows 98 / Mesa alternative (proposal): a state-scoped fallback. Mesa DRI drivers set a bit
  in `Fallback` while a state cannot be drawn (`savageFallback`, Mesa `savagetris.c`), render with
  swrast into the same buffers, and on the last bit clearing flush swrast and restore the hardware
  render callbacks. The Direct3D HAL reports the first unhandled command
  (`D3DHAL_DRAWPRIMITIVES2DATA.dwErrorOffset`) and the runtime draws only that remainder. For
  CiukiOS: (1) render3d drops `whole_context_fallback` for AUTO and uses the per-job software path
  the other backends already have, with a short hysteresis (keep software while the refused state
  key is unchanged) to bound readback cost; (2) opengl32 `refuse()` syncs and draws the refused
  primitive in software on the RAM checkpoint, marks the attachments dirty for a `load` before the
  next hardware batch, and keeps `hardware_failed` for real faults only (`fail()` on a provider
  error, timeout or loss).

## Sources

- Linux v6.12 `sound/pci/es1968.c` (`es1968_measure_clock`, `__snd_es1968_probe`):
  https://raw.githubusercontent.com/torvalds/linux/v6.12/sound/pci/es1968.c
- Mesa savage DRI `savagetris.c` (`savageFallback`), chromium mirror at 3a0db227:
  https://chromium.googlesource.com/chromium/deps/mesa/+/3a0db227ffe90888ad760c61a63226988c974e00/src/mesa/drivers/dri/savage/savagetris.c
- Mesa 7.11.2 release (mga, mach64, r128, radeon, sis, unichrome, i810, i915, tdfx DRI drivers):
  https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2
- Linux v6.12 `drivers/ata/libata-core.c` (`ata_dev_same_device`, `ata_dev_revalidate`).
- Direct3D DDI `D3dDrawPrimitives2` error offset: Microsoft Windows driver documentation
  (D3DHAL_DRAWPRIMITIVES2DATA, dwErrorOffset).
- Per-family register sources: `docs/design/f7-family-*.md`.

## Host tests

One new case per converted driver shows that with the gate off a numeric mismatch (a fake-silicon
`color_bias` on every 3D fragment) leaves the feature enabled while a real fault (hang, guard,
stuck FIFO, copy corruption, failed self-check, stalled DMA, floating bus, display kept off) still disables it. The
existing suites set the gate in `main` and keep testing the oracles. See the report
`build/codex/fx-trust-hw.md` for the commands and counts.
