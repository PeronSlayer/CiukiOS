# fx-swgl-sse: faster software OpenGL on Pentium III (SSE/MMX spans), Quake III at 640x480

- **Written:** 2026-11-04 14:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-swgl-sse`, branch `wt/fx-swgl-sse` from `wt/beta-img18`.
- **Evidence:** the owner's beta-img18 hardware trial; boot log in the worktree at `build/codex/t23-img18-BOOT.LOG` (`grep -a`), lead analysis `build/codex/t23-img18-analysis.md`, and the perfdos/perfgl reports in `build/codex/` where present.

Quake III ran ~5 fps on the trial machine because the Savage 3D probe refused and the software rasteriser draws every frame (`opengl32/backend.c` `gl_hw_software()`/`sw_triangle()`; main thread ~70 % user time). The perfgl item (worktree `CiukiOS-wt-fx-t23-perfgl`, uncommitted, report there) added an exact LOD cache and removed presentation staging; this item builds on its report but is branched separately.

## Implement

1. Profile the Quake III-like workload with the existing host cost models at 640x480 (texture+lightmap multitexture, depth test, blending, fog) and list the dominant per-pixel and per-vertex costs.
2. Runtime CPU dispatch (CPUID SSE/MMX/CMOV, OS support for FXSR/SSE state in the kernel's context switch: verify CR4.OSFXSR/OSXMMEXCPT and FXSAVE per thread, fix it if missing) and SIMD span routines for the dominant paths; perspective-correct texturing per span segment, bilinear only where requested; the scalar path stays the reference.
3. Exact output: pixel-identical to the scalar reference where OpenGL requires invariance, documented tolerances elsewhere, checksums in the host replay.
4. Target: at least 2x on the 640x480 host replay; report the measured gain per routine.

## Host proof

Replay checksums against the scalar path, CPU dispatch tests (no SSE, SSE), context-switch preservation of XMM state, i686 compilation with the SDK toolchain.

## Rules

Research the primary sources first (Intel SDM, the hardware vendor documents in `third_party/` and the driver pack, the Windows 98 Resource Kit in `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation) and record the links and decision in `docs/validation/<id>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation; list the exact QEMU command and the serial records the next hardware trial must show. Never trade correctness for speed; keep real-time and lock rules. Report in `build/codex/<id>.md`.
