# fx-q3-savage: Quake III on the T23's Savage: scissor, texture size, sampler, submit timeout

- **Written:** 2026-11-10 20:00 by the lead.
- **Base:** `wt/beta-img34it` at `0fe19ed0a` or later (worktree `../CiukiOS-wt-fx-q3-savage`).
- **Owner method** (AGENTS.md "Driver method"): trust the hardware, copy working driver sequences
  (Mesa savage).
- **T23 evidence** (package 10, identity 982b2c54; log excerpt:
  `build/lead-scratch/t23-3d/boot47-982b2c54-quake3-gl.txt` in the main tree):
  - 3D is qualified, Quake III selects `render3d`, and **370 draws ran on the GPU**.
  - The per-draw fallback then sent most draws to the CPU:
    - `reason=scissor draw` and `scissor clear`, on almost every in-game draw (Quake III scissors every view);
    - `reason=texture-layout draw` for 512x256 and 512x512 textures;
    - `reason=sampler draw` for one 32x32 texture with `f=2601/2601 w=2900/2900 e=2100`.
  - The context was then lost:
    `[gl] hardware lost c=16 site=171 code=-110 permanent=1`, which is a `submit` returning
    ETIMEDOUT (`sdk/win32/opengl32/backend.c` at the T23 build `18373caf5`), counted as a real fault.
    Everything went to software for good (`hardware=0 failed=1`).

## What to do (Mesa savage sequences, recorded with file and version)

1. **Scissor in hardware:** the Savage4/IX scissor registers as Mesa `savagestate.c` programs them
   (`savageDDScissor`, `savageCalcViewport`, `DrawLocalCtrl` / `ScissorsStart` / `ScissorsEnd` for Savage4).
   - Carry the scissor rectangle in the render3d request (ABI version bump with abi_layout rows).
   - The GL backend accepts scissored draws and clears on the Savage path.
   - Clears honour the scissor rectangle.
2. **Texture size:** take the maximum texture size and layout from Mesa's savage driver (`MaxTextureLevels`,
   tiled layout per format) instead of the 256 cap; the limit is the heap. Keep the texture-layout
   validation for genuinely unsupported shapes only.
3. **Sampler:** identify why the 32x32 texture with min/mag 2601 (GL_LINEAR), wrap 2900 (GL_CLAMP) and env
   2100 was refused. GL_CLAMP is clamp-to-edge-or-border; Mesa's savage maps it, so map it the same way.
4. **Submit timeout:**
   - an ETIMEDOUT from submit or transfer while the engine is healthy is back-pressure, not a fault;
   - opengl32 retries or waits (bounded), and only a device loss, hang or quarantine is permanent;
   - re-check `transfer_bound_us=200000` against the T23's readback cost of a 640x480x32 target with depth;
   - the per-draw fallback's readbacks must fit the bound, or be sliced.
5. **Host tests:**
   - replay the exact refused states above (flags, sizes, filters) on the fake Savage: they stay on the GPU,
     and the output matches the software reference where the oracle runs (diagnostic);
   - the scissor clear and draw;
   - a submit timeout that is not permanent;
   - `test_gl.py` (with `quake3.c`), `test_render3d`, `test_libgl`, the savage tests and abi green.
6. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-q3-savage.md`, with the
   `[gl]` lines the next T23 Quake III run should show (`hw=` most draws, `refused=` near 0, no
   `hardware lost`).
