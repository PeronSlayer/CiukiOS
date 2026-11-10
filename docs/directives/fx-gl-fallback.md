# fx-gl-fallback: a state the hardware cannot draw falls back for that draw only (Mesa / Windows 98 model)

- **Written:** 2026-11-10 14:25 by the lead. **Base:** `wt/beta-img34it` at `7806e9f5e` or later (worktree `../CiukiOS-wt-fx-gl-fallback`).
- **Owner decision 2026-11-10** (AGENTS.md "Driver method"): trust the hardware as Windows 98 and Linux do,
  and copy working driver behaviour.
- **T23 evidence (a442412b, 5dc4dfc5):**
  - 3D is qualified, and Quake III selects `[gl] path=render3d reason=qualified`.
  - The render3d context is then released with `triangles=0 uploads=0`, and the next selection is
    `path=mmx-sse1 reason=context_failed`.
  - fx-trust-hw found the mechanism: `sdk/win32/opengl32/backend.c:417/420` sends any state the encoder
    cannot express (fog, a blend factor or filter, a large texture, …) to `refuse()` → `lose(c,1)` →
    `hardware_failed=1`. The context never returns to hardware.
  - The kernel does the same for six backends: `render3d.c` latches the context to software.
  - Package 9 adds `[gl] hardware lost site=<line> code=<n>` to identify the exact site on the T23.

## What to do

1. **Research and record** how Mesa (`swrast` fallback, the `Fallback` bit in the savage, r100/r200 and
   i915 classic drivers, `_tnl` fallback paths) and the Direct3D HAL (`D3DHAL_DP2` with `dwErrorOffset`)
   handle a state the hardware cannot draw: per primitive or per state, with the hardware context kept.
2. **opengl32:**
   - A refused state draws that primitive or batch on the CPU over a synchronised copy of the targets.
   - Then it re-uploads the touched region (or marks it dirty) before the next hardware batch.
   - The context stays on hardware; repeated refusals of the same state are cached, so the check is not
     re-run for every primitive.
   - `hardware_failed` stays only for real faults: device loss, hang, quarantine, a failed upload after a
     retry. A revocation by a new display generation is not a failure, as before.
   - Hysteresis: if more than a set share of the frame falls back, the whole frame may run on the CPU
     with a once-per-second log. Never latch for good.
3. **render3d (kernel):**
   - `whole_context_fallback` backends take the per-job software path that Savage, Matrox, Radeon,
     Intel and i810 already have.
   - No permanent latch on an AUTO refusal.
   - Keep the existing synchronisation guarantees.
4. **Logs:**
   - one line per distinct refused state per context, with flags, blend, filter, fog and texture size;
   - a per-second count of hardware and CPU draws while a context runs, so the next T23 run shows how
     much of Quake III reaches the chip.
5. **Host tests:**
   - Quake III's state mix (fog, multitexture lightmaps, blend factors, alpha test, polygon offset,
     textures up to 256 and larger) drives a context that stays on hardware, with mixed draws correct
     against the software reference;
   - a real fault still falls back for good;
   - `tests/host/win32/gl` (including `quake3.c`), `test_render3d`, `test_libgl` and the GPU family GL
     tests stay green.
6. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-gl-fallback.md`.
