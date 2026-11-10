# fx-gl-fallback: a state the hardware cannot draw falls back for that draw only

Directive: `docs/directives/fx-gl-fallback.md` (lead, 2026-11-10). Driver
method: AGENTS.md "Driver method" (owner decision 2026-11-10).

## Defect

On real hardware Quake III selected `[gl] path=render3d reason=qualified`; the
render3d context was then released with `triangles=0 uploads=0` and the next
selection was `reason=context_failed`. Two latches made any unexpressed state
permanent:

1. `sdk/win32/opengl32/backend.c` `batch()`: the provider's `accept()` returns
   negative whenever the encoder (`encode.h` `gl_hw_encode`) cannot express a
   command: fog, a blend factor, a filter, a texture above the sampled size,
   a UV/W/offset range, a partial colour mask or scissor. That went
   `REFUSE()` → `refuse()` → `lose(c,1)` → `hardware_failed=1`. The same
   happened for a single triangle above the batch pixel-work bound.
2. `src/kernel/drivers/video/render3d.c` `render3d_submit()`: for backends
   with `whole_context_fallback` (Mach64, ViRGE, SiS 300, 3dfx, Unichrome,
   VMware SVGA3D) an AUTO refusal moved every attachment of the context out of
   VRAM and set `c->hardware=false` for the rest of its life.

The defect class is "a refused state treated as a fault". Both sites, plus the
kernel's software-budget check for a hardware context's refused job (which
returned `-EAGAIN`, i.e. a submit failure that opengl32 turns into a permanent
loss) and the single attempt at a target upload, are fixed.

## Research

### Mesa classic DRI drivers (Mesa 7.11.2, the f7 source baseline)

Source: <https://archive.mesa3d.org/older-versions/7.x/7.11.2/>, unpacked
locally in `build/downloads/f7-sources/mesa-7.11.2/`.

- `src/mesa/drivers/dri/savage/savagetris.c` `savageFallback()` (lines
  1230–1275): a state the chip cannot draw sets a bit in `imesa->Fallback`.
  The first bit wakes the software setup (`_swsetup_Wakeup`) and the
  rasterizer is swrast; clearing the last bit (`_swrast_flush`) reinstalls the
  hardware render functions. The context, its buffers and textures stay; only
  the rasterization path changes, per state.
- Same file, `savage_fallback_tri()` (lines 560–573): `FLUSH_BATCH(imesa);
  WAIT_IDLE_EMPTY(imesa);` then `_swrast_Triangle()`. The CPU draw happens
  after the queued hardware work is flushed and the engine is idle, directly
  on the shared buffers. `savageChooseRenderState()` (lines 736–755) also has
  a per-primitive fallback (stipple, smooth points/lines) that changes only
  the draw function of that primitive type.
- `savagespan.c` `savageSpanRenderStart()` (lines 229–234): every software
  span pass starts with `FLUSH_BATCH` and `WAIT_IDLE_EMPTY` — the
  synchronisation guarantee.
- Fallback sites: `savagestate.c` 113/118 (logic op, blend equation), 853–866
  (colour mask), 1093/1183 (stencil without hardware stencil); `savagetex.c`
  1170/1422/1598/1645/1659 (texture modes the chip cannot sample),
  `savagetris.c` 885/888 (projective texture).
- `radeon/radeon_swtcl.c` `radeonFallback()` (779–806) and
  `r200/r200_swtcl.c` `r200Fallback()` (680–710): identical structure;
  `radeon_firevertices()` flushes queued vertices, `TCL_FALLBACK(...RASTER)`
  drops hardware T&L, swrast draws, and the last cleared bit restores the
  hardware path.
- `i915/intel_tris.c` `intelFallback()` (1215–1258): `intel_flush()` before
  entering; `_swrast_flush()` and reinstalled render functions when leaving.
  `intel_span.c` `intelSpanRenderStart()` (310) flushes before CPU spans.

Result: in every classic driver an unsupported state is a per-state (and for
some primitives per-primitive) software draw on the same buffers after a
flush and idle wait; the hardware context is never retired.

### Direct3D HAL (Windows 98 DDK model)

- `D3DHAL_DRAWPRIMITIVES2DATA`:
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/ns-d3dhal-_d3dhal_drawprimitives2data>
  — on failure the driver writes in `dwErrorOffset` the offset of the first
  `D3DHAL_DP2COMMAND` it did not handle; `D3DERR_COMMAND_UNPARSED` asks the
  runtime to parse the execute buffer from there.
- `D3dDrawPrimitives2` callback:
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/nc-d3dhal-lpd3dhal_drawprimitives2cb>
  — the same per-command error offset for any failure.

Result: the unit of refusal is the command, not the device or the context;
the runtime handles the unparsed command and the driver continues with the
next buffer. (Unsupported render states are normally degraded by the HAL and
detected by the application through `ValidateDevice`; the GL model here
follows Mesa, which draws them exactly on the CPU.)

## Decisions

### opengl32 (`sdk/win32/opengl32/backend.c`)

- `accept() < 0` and the single-triangle pixel-work refusal are per-draw
  refusals: the draw or clear goes to the scalar path. `gl_hw_triangle()` /
  `gl_hw_clear()` already call `gl_hw_software()` first, which submits the
  journal, waits for completion and reads the targets back
  (`gl_hw_sync`, the `FLUSH_BATCH`/`WAIT_IDLE_EMPTY` equivalent) and clears
  `loaded`, so the next hardware batch uploads RAM again before it draws
  (`ready()`), or skips the upload when it fully clears every attachment.
  The provider API transfers whole attachments, so "re-upload the touched
  region" is implemented as "mark dirty, reload once".
- Refusal cache: up to 8 refused states per hardware context (state copy
  without the per-triangle polygon offset, texture revisions, clear mask).
  A cached state skips `accept()` and goes to the CPU. Because some encoder
  rules depend on the vertices (UV, W, offset ranges), a cached state is
  re-probed at skip 1, 2, 4, …, 64 and then every 64; the first acceptance
  marks it vertex-dependent and it is checked per draw from then on.
- `hardware_failed` is now reached only from `FAIL()`: submit, finish, read,
  presented-copy read, staging allocation and a target upload that fails
  twice (one retry). A revocation by a new display generation stays
  non-permanent (`revoked()`), unchanged.
- Hysteresis (`gl_hw_frame`, called at `SwapBuffers` and the native frame
  end): a frame with more than one hardware-to-CPU switch and more refused
  than hardware draws, or more than 16 switches, makes the next frames run
  whole on the CPU: 1, 2, 4 … up to 64 frames while retried frames stay over
  the bound; a hardware frame under the bound resets it. Never permanent.
- Logs:
  - `[gl] refused state c=<rc> n=<k> reason=<class> draw|clear flags=<hex>
    [mask=] [blend=src/dst] [alpha=func/ref] [depth=func] [cmask=]
    t0=<w>x<h> i=<internal> f=<min>/<mag> w=<s>/<t> e=<env> [t1=…] w= h=`:
    one line per distinct refused state per HGLRC (32 signatures, then only
    counted). `reason` is the census class of the first encoder rule under the
    fully qualified reference profile (`fog`, `texture-layout`, `blend-pair`,
    `sampler`, `uv-range`, `w-range`, `offset-range`, …), `device-caps` when
    only this adapter's capabilities refused it, `pixel-work` for the batch
    bound. Flags: 1 depth test, 2 depth write, 4 alpha test, 8 blend, 10 fog,
    20 stencil, 40 scissor, 80 unit 0, 100 unit 1, 200 colour mask, 400
    polygon offset, 800 RGB565, 1000 D24, 2000 second colour, 4000 colour
    disabled, 8000 clear.
  - `[gl] draws c= ms= frames= hw= cpu= refused= switches= cpu_frames=
    states= hardware= failed=`: once per second (GetTickCount / CLOCK_MONOTONIC;
    every 64 frames without a clock) while a context has used the hardware
    path; `hw` provider draws, `cpu` scalar draws, `refused` the CPU draws of
    refused states, `switches` the hardware-to-CPU transitions, `cpu_frames`
    whole CPU frames of the hysteresis.
  - `[gl] cpu frames c= frames= hw= refused= switches=`: when the hysteresis
    starts whole CPU frames, at most once per second.

### render3d (`src/kernel/drivers/video/render3d.c`)

- The `whole_context_fallback` latch and the backend flag are removed. Every
  backend takes the per-job software path that Savage, Matrox, Radeon, Intel
  and i810 already used: `render3d_step()` synchronizes the job's
  device-resident attachments (`sync_owned`, presenter retries bounded by
  `R3D_SYNC_RETRY_US`) before the scalar slice and marks the written ones
  non-resident; the next hardware job uploads the canonical shadow.
- Checked per backend that a non-resident attachment is uploaded before the
  next execute: Mach64 `upload()` (`mach64_3d.c` 374), SiS `transfer(…,true)`
  (`sis3d.c` 334), VMware `upload` (`vmwaresvga3d.c` 687), ViRGE `upload()`
  every job (`virge3d.c` 334), 3dfx `upload()` of both attachments every job
  (`tdfx3d_experiment.c` 464), Unichrome `upload()` unless initialized by the
  job (`unichrome3d_backend.c` 384) and its `download` hook for stale shadows.
  The five backends without `download` read their attachments back in every
  execute, so the shadows a scalar job reads are canonical.
- A hardware context's refused job is no longer rejected with `-EAGAIN` above
  the software-context budget `R3D_PIXEL_BUDGET`; it is bounded by the
  hardware `max_pixel_work` checked first and runs in 1 ms scalar slices.
- Contract text 7.2 of `docs/design/f7-3d-acceleration-contract.md` ("use the
  software backend for the whole frame/context") is superseded by this
  record; see the amendment note added there.

## Host evidence

See `build/codex/fx-gl-fallback.md` for the commands and counts. The new
regression test `GLTests.test_hardware_mixed_fallback`
(`tests/host/win32/gl/quake3.c` `gl_quake3_mixed`) drives the Quake III state
mix (multitexture lightmaps, DST_COLOR/ZERO lightmap pass, alpha-tested and
blended cutouts, additive polygon-offset effects, ADD HUD, 256/128 textures)
through production GL/GDI/wire and the fake Savage, with fogged models and a
512x512 cutout texture: those 800 triangles go to the CPU, 3800 stay on the
GPU, the context stays on render3d, all-CPU frames are byte-identical to the
software reference and mixed frames stay within the diagnostic bound; a frame
over the hysteresis bound gives one whole CPU frame, the next frame is mixed
again and plain frames return to 4600 GPU triangles; a real fault (the kernel
retires the process's contexts) still selects `context_failed` for good.
On the old code the first fogged model was `REFUSE()`d: the context was lost
at frame 1 (`hardware lost … permanent=1`) and every later frame had zero GPU
draws, which the test rejects.

## Still needed on hardware

The next real-hardware Quake III run should show, in the serial capture:
`[gl] path=render3d phase=select reason=qualified`, no `[gl] hardware lost`
with `permanent=1` and no later `reason=context_failed`; the
`[gl] refused state` lines name the states the Savage encoder refuses; the
`[gl] draws` lines give the per-second hw/cpu split and the switch count;
`[gl] cpu frames` shows whether the hysteresis engaged.
