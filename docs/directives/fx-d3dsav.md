# fx-d3dsav — Direct3D through wined3d qualified on the S3 SuperSavage, open to every D3D client (2026-11-22 18:35)

Model claude-opus-5-5, effort xhigh. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-d3dsav (branch wt/d3dsav, integration head).
No commits, no git commands that change the index or history, no QEMU, no image builds (the lead runs QEMU and the trial
machine over SSH). Beta item 11 of build/codex/beta-gap-audit-2026-11-22.md (owner 2026-11-05: Direct3D through wined3d
is in the beta). Driver method rules of AGENTS.md apply (complete upstream code, list every change to upstream).

## State

- Wine 9 wined3d/ddraw/d3d8/d3d9 run behind the `ddraw-wined3d@1` shim (ba362064b), today limited to hl.exe's hw.dll;
  config/wine-upper.json `direct3d_candidates.qualified = false`.
- /home/peronslayer/Desktop/CiukiOS/build/codex/fx-d3d-report.md (round 5, 2026-11-15): D3D7/8/9 host scenes pass on
  Matrox G400, i810 and VIA; **on Savage, SiS and Rage 128 the basic texture-stage scenes fail**: stage-0
  COLOROP/ALPHAOP MODULATE TEXTURE/DIFFUSE gives 21 GL errors, stage-1 TEXTURE/CURRENT MODULATE 28, SRCALPHA blending 28.
  No fixture exposes S3TC/DXTn. Windowed hardware rendering, gamma, multiple back buffers are not qualified. PE32 calling
  convention evidence missing. fx-d3dcaps-report.md has the caps work.
- The trial machine is a SuperSavage (Mesa 7.11.2 classic savage + Linux savage DRM ported whole); Quake III and
  Half-Life run there in hardware OpenGL.

## Work

1. Missing combiner on Savage (and SiS, Rage 128): find why wined3d's fixed-function pipeline emits GL errors there
   (which extension it assumes: ARB/EXT_texture_env_combine, NV_register_combiners, ATI_fragment_shader, ARB_fragment_
   program) and what the Mesa savage driver really exposes. Fix it the upstream way: if wined3d has (or older Wine
   releases had) a fixed-function path for GL 1.1 texenv modes (REPLACE/MODULATE/DECAL/BLEND/ADD) without combine, use
   that code; if the Savage hardware supports more combine modes than the Mesa savage driver exposes, check upstream
   Mesa/savage history before touching it. The stage operations a D3D6/7 game of 1998-2001 uses on this hardware
   (MODULATE, SELECTARG1/2, ADD, MODULATE2X, BLENDTEXTUREALPHA, alpha blending, alpha test, fog, specular) must render
   without GL errors, or be reported unsupported through the caps exactly as the Windows Savage driver did (D3DTEXTUREOPCAPS
   of the S3 Savage Windows 98 driver: find its documented caps).
2. S3TC: S3 SuperSavage supports S3TC in hardware. Check Mesa 7.11 savage (savagetex.c, extension list) and the Linux
   savage DRM for DXT1/3/5 texture formats; expose DXT1-5 to wined3d if the driver supports them (with the upstream
   decompression library if Mesa needs one), else record why not.
3. Open the shim to every Direct3D client (ddraw D3D7 interfaces, d3d8, d3d9) with per-process fallback to the
   default DirectDraw when the GL provider refuses, instead of the hl.exe/hw.dll scope; windowed hardware rendering and
   fullscreen gamma as Windows 98 + Savage did. Keep the DirectDraw 2D regressions green.
4. PE32 evidence: run an authored D3D7 and a D3D8 test program (built with the repository's PE toolchain) on the H1
   harness through the real loader (calling conventions, COM vtables, threading), and add an acceptance case the lead can
   run in QEMU (software path) and on the trial machine (Savage path) with records proving the GL provider, no GL
   errors and frame timings.
5. Host suites: d3d/ddraw/wined3d, win32 gl, render3d (savage owner), wine upper checks (record/evidence procedure of
   fx-winerecord if wine-upper hashes change), l10n, classification of new files. Report build/codex/fx-d3dsav-report.md
   with the exact QEMU and SSH commands for the lead.

## Lead decisions on round 1 (2026-11-22 20:40) — round 2

Round 1 committed (4a6946172) and merged (e2cb373eb, clean).
1. Savage combiner: approved research — Luc Verhaegen's mesa-dri-savage tree, older XFree86/DRI savage trees, VIA/S3
   published register documentation (Savage4/SuperSavage programming guides), the driver packs under third_party/ (read
   only; never copy Microsoft/S3 binaries' code). Implement combiner support only from such a source (record file and
   version per sequence, driver method rule 2); if no source documents the registers, keep the reported subset and record
   the research.
2. Direct3DCreate8/9 when GL is refused: follow Windows 98 — return the object; CreateDevice fails with
   D3DERR_NOTAVAILABLE (and the D3D7 path the equivalent DDERR), so games take their own fallback paths.
3. Classify at process start: the executable and its static DLL closure are scanned for IID_IDirect3D* (and the
   Direct3DCreate8/9 imports); a match selects Wine's DirectDraw for the whole process, so LoadLibrary-only clients work.
4. Windowed hardware rendering and fullscreen gamma: implement now (presenter + kernel lease/gamma paths as Windows 98 +
   the Savage driver behave; gamma through the Savage palette/gamma registers as the Linux savage DRM/X.Org savage
   driver programs them). Coordinate with the boot-map and animation lanes: kernel structures allocated at probe/open,
   no new large statics (fx-bootmap is moving them out of BSS).
5. Max texture size: check what Mesa savage reports for SuperSavage vs the Windows caps (2048) and fix the fixture or
   the driver to the upstream value.
6. Rerun the UBSan matrix, d3d/ddraw/gl/Mesa Savage suites, the full render3d suite (no 1-hour cap: run it in parts),
   acceptance schema; give the exact QEMU (acc-d3dsav) and trial-machine commands.

## QEMU evidence for round 3 (2026-11-22 23:10, image 382f030d, integration fa8e820fc with your round 1)

acc-d3dsav: d3d8 PASS (path=fallback, reason=no-direct3d8 — QEMU has no Savage). d3d7 FAIL: `[win32] start pid=12
exe=...d3dsav.exe ... shims=` (empty: the start classification did not select Wine's DirectDraw for d3dsav.exe), then
`[d3dsav] path=fallback api=7 reason=no-direct3d hr=80004002` and no RESULT line within 600 s: the D3D7 fallback path
hangs. Evidence: /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-d3dsav/3a911bf5/serial.log
(79f14440 for d3d8). Round 3 item 0: why the shim was not selected for this executable on the image (the IID scan, the
SHIMS.INI defaults, the software GL provider in QEMU), and why the fallback D3D7 path never ends; fix both.

## Lead decisions on round 2 (2026-11-22 23:50) — round 3

Round 2 committed (7e6aa5642) and merged (bf6683b37); ABI PASS. Combiner: stop (no documented source; 0x104f stays).
16-bpp gamma refused as X.Org: accepted. FULLSCREENGAMMA per family with the 16-bpp refusal at mode set: accepted. The
three private exports: accepted.
0. FIRST the "QEMU evidence for round 3" section above (that run had your round 1 only): with round 2's start-time
   classification and no-HAL D3D7 object, check on the H1 harness that d3dsav.exe 7 ends with a RESULT line on the
   software path (QEMU) — find where the old fallback path hung and make sure no D3D7 path can hang (bounded waits,
   errors reported) — and that the shim is selected for d3dsav.exe on the image layout.
1. Exercise windowed D3D7 in d3dsav.exe and the fixture (a "7 w" mode), as for D3D8/9.
2. Rerun the Direct3D matrix, ddraw, loader, acceptance schema; give the QEMU commands for the three acc-d3dsav cases.

## Lead decisions on round 3 (2026-11-23 01:00) — round 4 (after the upd12o package)

Round 3 committed (02fe8781f) and merged (4e664ea4d); it goes into upd12o with its three QEMU cases. Decision 2 (no
fourth QEMU case for windowed D3D7): accepted.
1. Windowed D3D7 on Savage (read-back per Blt): implement the design of section 6.3 (render target bound to the
   window's back buffer so a full-window Blt becomes a hardware window present), with tests for render-target switching
   in Wine's no-FBO mode and the fallback on families without window presents. Measure on the T23 model.
2. After the trial-machine runs (the lead will send the records), qualify direct3d_candidates where the evidence holds.

## Lead decisions on round 4 (2026-11-23 02:20) — round 5 (after the upd12o package)

Round 4 committed (merged after the package). Decisions 1-3 accepted (present through the window's own swap at one
extra copy; the recorded primary read-back limit; the fourth private WineD3D export).
1. Decision 4 approved: the kernel refuses a windowed GL open (GPU window region) on families without window presents,
   so those windows fall back to software rendering instead of failing every swap; tests for each family.
2. The two host checks that flag apps/desktop/anim3d_mesa.c:101 (display driver names) and build_desktop.py
   (test_mesa_sdk): fix them (they come from fx-anim3d's merge; the checks are right or need an allowance with reason).
3. Rerun the Direct3D matrix, gl, WGL scripts, render3d owner tests; report.

## Lead decisions on round 5 (2026-11-23 03:25) — round 6 (after the upd12o package)

Round 5 committed (merged with rounds 4-5 after the package). Decision 2 (native Mesa limits) confirmed.
1. Decision 1 approved: gl_caps_window private opengl32 export; WineD3D reports windowed rendering only where the
   family presents windows (Savage today); Wine patch and builds re-recorded (fx-winerecord procedure if wine-upper
   changes); a windowed D3D case per family in the host matrix.
2. Decision 3: set the native limit from a measured budget — compute the worst-case call-chain stack of the desktop's
   Mesa paths (static call graph with frame sizes, or a host run with stack painting on the T23 scenes) and check it
   against the desktop's 3D thread stack with a recorded margin; keep the half-stack rule only if the measured chain
   needs it.
3. Rerun the matrix, gl, WGL scripts, mesa sdk test; report.

## Lead decisions on round 6 (2026-11-23 05:00) — round 7 (after the upd12o package)

Round 6 committed. Stack margin 256 KiB: accepted.
0. QEMU evidence on the upd12o image (aa926f0b, your rounds 1-3): acc-d3dsav-d3d7 PASS, -d3d8-windowed PASS,
   -d3d8 FAIL: the program logs `[d3dsav] RESULT pass path=fallback api=8` and exits 0 (serial in
   /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-d3dsav/e50fc996/serial.log), but the case's
   `outcome` step timed out after 600 s: a step before it waits for something the fallback full-screen path never does,
   so `outcome` starts after the RESULT line. Fix the case (steps that depend on the path are skipped on the fallback
   path, outcome since the program start), with a host test.
1. Reset of a full-screen D3D8/9 device to windowed on families without windowed rendering: refuse with
   D3DERR_INVALIDCALL as proposed.
2. Mach64: the capability-context release runs the driver's DMA flush and exits the process — fix it here (the Mesa
   mach64 port's flush path on context release, as upstream Mesa 7.11.2 mach64 does it), with a host test.
3. d3dsav.exe: a refused windowed device switches to full screen itself (as games do).
4. Rerun the matrix, d3d suites, acceptance validate; report.

## Lead decisions on round 7 (2026-11-23 05:45) — round 8

Round 7 committed. Decision 1 (device left D3DERR_DEVICENOTRESET after a refused windowed Reset): confirmed.
1. Decision 2 approved: a D3D7 game that returns DirectDraw to the normal cooperative level while its 3D device exists,
   on a family without windowed rendering — refuse the level change as Windows reports (or keep a valid swapchain), never
   leave a device without one; fixture case and a test.
2. ResetEx: add a D3D9Ex device to the fixture and test the shared path.
3. Rerun the matrix and d3d suites; report.

## Lead decisions on round 8 (2026-11-23 06:45) — round 9

Round 8 committed (a8bb4e4ae).
1. Decision 1: the real CPU 2D path in WineD3D for DirectDraw at the normal cooperative level without a device on
   families without windowed rendering (Lock, Blt, colour fill, Restore of the primary, SetDisplayMode) — Windows
   behaviour. Design first in the design record (where the surfaces live, how they reach the screen through the
   presenter/GDI as the authored DirectDraw already does), then implement; until it lands, no NULL dereference may
   remain: every one of those calls returns a clean error.
2. Decision 2: yes, add the d3dsav.exe switch that sets the level again with a live device (trial-machine evidence).
3. Rerun the matrix (UBSan + ASan on two families), ddraw 2D regressions, test_d3dsav; report.

## Lead decisions on round 9 (2026-11-23 07:55) — round 10

Round 9 committed (35cb10f2e).
1. Decision 1: option (b). While the full-screen swapchain is parked at the normal cooperative level with a live device,
   present the primary through the clipper window by GDI (the authored DirectDraw's route) and run the 2D blits on the
   CPU path between the map bindings; the device's own draws stay invisible on these families. Design note first in the
   design record (how the device's render target and the CPU copies stay coherent, what happens on the return to full
   screen and on Release), then implement, with fixture cases and tests.
2. Decision 2: yes, add `d3dsav.exe 7 <frames> 2` (normal level, no device: offscreen Lock/Blt/colour fill and a clipped
   primary Blt into its window, records of the read-back pixels) and an acceptance case the lead can run on the trial
   machine at 16 bpp; keep the existing modes unchanged.
3. Rerun the matrix (UBSan + ASan on two families), ddraw 2D regressions, test_d3dsav, acceptance validate; report.

## Lead decisions on round 10 (2026-11-23 08:50) — round 11

Round 10 committed. The lead merges rounds 4-10 after the upd12o package with QEMU acc-d3dsav (all cases) first.
1. Decision 1: check it now against Wine's ddraw conformance tests (dlls/ddraw/tests/ddraw7.c, d3d7.c: primary creation
   at the exclusive level with a live device, depth view, render target state) and the DirectX 7 SDK text; follow what
   the tests record for Windows, with a fixture case.
2. Decision 2: keep the fix limited to the parked case; record the upstream behaviour on SiS/Rage 128 as a measurement
   item for the trial-machine-class hardware (no change without a measurement).
3. Close the round 8 case: a windowed device whose program points it at a new flip chain with SetRenderTarget (binding
   after the level change), with a fixture case and tests.
4. Rerun the matrix (UBSan on every family, ASan on two), test_d3dsav, ddraw 2D regressions, acceptance validate; report.

## Lead decisions on round 11 (2026-11-23 09:52) — round 12

Round 11 committed.
1. Decision 1: keep the contents of video-memory surfaces when a primary is created at the exclusive level (Windows
   does not list it as a loss event; a game that loads textures before creating its primary must not see them blank).
   Implement it in this round, with a fixture case and the negative run.
2. Decision 2: the unload mark's broad scope (GPU Clear on contents already gone, any discarding unload): accepted.
3. Add a d3dsav.exe mode that exercises round 11's state save and this round's content preservation on hardware, with
   the records the lead reads on the trial machine, and its acceptance case.
4. Rerun the matrix (UBSan every family, ASan two), test_d3dsav, ddraw 2D regressions, acceptance validate; report.
