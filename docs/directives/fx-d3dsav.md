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
