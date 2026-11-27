# fx-q3-savage: Quake III on the Savage IX: scissor, texture size, sampler, submit back-pressure

Directive: `docs/directives/fx-q3-savage.md` (2026-11-10). Base `wt/beta-img34it` at `0fe19ed0a`.
Method: AGENTS.md "Driver method" (owner decision 2026-11-10): trust the hardware as Windows 98
and Linux do, copy working driver sequences, record source file and version.

## Evidence (T23 boot 47, identity 982b2c54)

Quake III selected `render3d` (`reason=qualified`, depth 24, stencil 8, 640x480). The per-draw
fallback then refused eight distinct states:

| n | reason | state (flags, factors, texture) |
| --- | --- | --- |
| 1 | texture-layout | 10c8, blend 302/303, t0 512x256 RGB, LINEAR, GL_CLAMP, MODULATE |
| 2 | texture-layout | 10c3, LEQUAL, t0 512x512 RGB, LINEAR, REPEAT, MODULATE |
| 3 | scissor clear | 90c3, mask 100 (depth only) |
| 4 | scissor | 10c3, t0 128x128 RGB REPEAT MODULATE |
| 5 | scissor | 10c9, blend 1/1, t0 128x128 |
| 6 | scissor | 11c9, blend 1/1, t0 + t1 256x128 RGBA, t1 env GL_ADD |
| 7 | scissor | 10c9, blend 1/1, t0 64x128 RGBA |
| 8 | sampler | 10c8, blend 302/303, t0 32x32 RGBA, LINEAR, GL_CLAMP, MODULATE |

Then `[gl] hardware lost c=16 site=171 code=-110 permanent=1` and `[3d] runtime state=release ...
triangles=0 ... uploads=2 upload_pixels=614400`: no hardware job ever completed. Site 171 is
`gl_hw_flush`'s submit, whose provider first WAITs (100 ms) for the previous job. That job had to
upload the 640x480 colour and D24S8 targets through the aperture, one uncached access per pixel,
under the single 200 ms `SAVAGE3D_READBACK_US` bound.

Transfer cost on the T23 (from the same boot's and earlier qualification records, an estimate,
not a measured specification): the D24S8 gate reads every 16th row of three 640x480 attachments
plus their guard pages (about 66 000 accesses) in `read_us` of about 50 ms, so about 0.75 us per
uncached read; the minimum's uploads give about 0.4 us per write. A 640x480 colour + D24S8 upload
is then about 614 400 x 0.4 us = 246 ms, and each attachment's download about 230-300 ms: both
exceed 200 ms, so the bound cannot hold one full attachment pair on this machine.

## Sources

- Mesa 7.11.2 `src/mesa/drivers/dri/savage/savagestate.c` (`savageDDScissor`, lines 621-635:
  the scissor is mirrored, not programmed) and `savageioctl.c` 570-589 (`savageFlushCmdBuf`:
  the GL box is turned into window coordinates, clipped to the drawable and intersected with the
  cliprects sent to the kernel). Local copy: `build/downloads/f7-sources/mesa-7.11.2/`.
- Linux v6.1 `drivers/gpu/drm/savage/savage_state.c`: `savage_emit_clip_rect_s4` (62-86) programs
  the clip box into DrawCtrl0 (register 0x35: x1 bits 10-0, y1 bits 23-12) and DrawCtrl1 (0x36:
  x2-1 and y2-1), mask `SAVAGE_SCISSOR_MASK_S4` 0x00FFF7FF (`savage_drv.h` 346);
  `savage_dispatch_clear` (802-870) fills each clip box with `BCI_X_Y(x1,y1)` / `BCI_W_H(w,h)`
  (`savage_drv.h` 442-443). Local copy: `build/downloads/f7-sources/linux-6.1-drm/`.
- Mesa 7.11.2 `savage_3d_reg.h` 256-285 (`savageRegDrawCtrl0/1` bit fields) and 640-660 (S4
  register map: drawCtrl0 0x35, drawCtrl1 0x36).
- Mesa 7.11.2 `savage_xmesa.c` 413-440: `MaxTextureUnits` 2 on Savage4 and later, and
  `driCalculateMaxTextureLevels(heaps, ..., 4 bytes per texel, 11 (2048x2048), 0, 0, 0,
  12 mipmaps, GL_FALSE, 0)`; Mesa 7.7 `dri/common/texmem.c` 792-1036
  (`texels_this_map_size`: 4/3 of level 0, `fill_in_maximums`, `get_max_size`: a size counts
  when a full mip chain fits once per texture unit).
- Mesa 7.11.2 `savagetex.c` 350-367 (`savageTexImageSize`, the per-level layout CiukiOS already
  uses in `mip_size`) and 1080-1104 (`savage4_set_wrap_mode`: `GL_CLAMP` and `GL_CLAMP_TO_EDGE`
  both program `TAM_Clamp`).

## Decisions

1. **Hardware scissor (wire v4).** `CIUKI_R3D_VERSION` 3 -> 4; new flag `CIUKI_R3D_SCISSOR`
   (512) and `struct ciuki_r3d_scissor {x, y, width, height}` appended to `ciuki_r3d_draw`
   (offset 28804, size 28820), in target pixels with a top-left origin, non-empty and inside the
   target, all zero without the flag (ABI rows in `tests/host/abi_layout_test.c`).
   - opengl32 clips the GL box to the target and flips it as Mesa does (`gl_hw_scissor_rect`);
     a partial scissor needs the device's `CIUKI_R3D_SCISSOR` feature, an empty box is still a
     refusal (`reason=scissor`).
   - Savage: DrawCtrl0/DrawCtrl1 carry the box exactly as `savage_emit_clip_rect_s4`; without a
     scissor they keep the whole-target box every earlier job programmed. Clears fill only the box
     (`savage_dispatch_clear`), including the masked D24S8 depth-only clear. A scissored clear no
     longer stands in for an attachment upload unless its box covers the whole target.
   - The flag is not in `R3D_ALL_FEATURES`: every other backend still lacks it, and render3d draws
     scissored jobs of those on the scalar path (which now honours the box) under `R3D_AUTO`.
2. **Texture size.** `savage3d_texture_limit` applies Mesa's rule to the texture pool: the largest
   power of two whose full mip chain (4/3 of level 0, 4 bytes per texel, 4 KiB granularity) fits
   twice. CiukiOS's tiled layout, `R3D_MIPS` and the wire stop at 1024; 256 (the f7-11 qualified
   cap) stays the floor, since `texture_reserve` already pins both bound textures and evicts the
   rest. T23 pools: 10 555 392 bytes (640x480) and 2 887 680 bytes (1024x768 desktop) both give
   512, so 512x256 and 512x512 run on the chip. The Savage tiled layout per level is unchanged
   (`savageTexImageSize`).
3. **Sampler and trusted sampling.** The 32x32 GL_CLAMP texture was refused by
   `gl_hw_clamp_interior` (coordinates at the border texels), an exactness rule of the precision
   oracle. Under the owner decision of 2026-11-10 the Savage reports
   `CIUKI_R3D_TRUSTED_SAMPLING` (when `savage3d_precision_gate` is off, the default): GL_CLAMP maps
   to the chip's clamp as Mesa maps it, and the encoder sends any vertex inside the wire ranges
   (REPEAT rebasing and reciprocal-W normalization are exact; a W ratio above 65536 or a local
   coordinate beyond +-16 is a wire limit and still refused). Other adapters keep their
   envelopes; the census reference is the trusted Savage.
4. **Submit and transfer back-pressure.**
   - Kernel: a runtime upload or download that reaches `SAVAGE3D_READBACK_US` keeps its progress in
     `render3d_resource.transferred`, restores the borrowed registers and answers `-EAGAIN`
     (`transfer_slices` in the release record). render3d keeps the job queued (no loss, no context
     failure) and the next slice resumes; a READ answers `-EAGAIN` and is retried. The 1 ms window
     check on a stalled bus, guard corruption and every other engine error are unchanged.
     `transfer_bound_us=200000` stays: it is the worker's slice, no longer a bound on a whole
     640x480 transfer (246 ms of uploads and 2 x 230-300 ms of downloads on the T23).
   - opengl32 provider (`provider.inc`): EAGAIN/EBUSY (nothing queued or created) and ETIMEDOUT of
     an idempotent call (WAIT, READ, UPLOAD, PRESENT) are retried up to 64 times, 1 ms apart when the
     call did not block (each WAIT blocks up to 100 ms). SUBMIT, TEXTURE, RESOURCE and OPEN are never
     repeated after a wire timeout; QUERY is never paced.
   - opengl32 backend: ETIMEDOUT/EAGAIN/EBUSY that survive those retries close, replay and reopen
     the context (`[gl] hardware lost ... permanent=0`). Eight such losses without a completed
     readback or presented frame in between are a hang and the ninth is permanent. Device loss and
     quarantine (EIO, ENODEV, ...) stay permanent at once.

## Tests

- `tests/host/savage3d_q3.inc` (`savage3d_backend_test q3`, `test_render3d.py test_q3_savage`):
  texture limit values on the T23 pools; DrawCtrl0/1 words; scissored colour and depth-only D24S8
  clears; scissored triangles equal to the scalar path; partial versus full scissored clears and
  the upload rule; wire validation; a 640x480 colour + D24S8 upload at 0.4 us per write (2 steps,
  1 slice) and downloads at 2 us per read (4 calls each) with no context failure. On the old code
  (`git show HEAD:` sources with a 256 shim) the same suite fails 20 checks, the first transfer
  one at `savage3d_q3.inc:89` (the upload's `-ETIMEDOUT` failed the context).
- `tests/host/win32/gl/q3savage.c` (`engine --q3-savage`, `test_gl.py`): the eight refused
  states through the production GL/GDI/wire on the fake Savage with the T23 heap and transfer
  costs: every triangle on the GPU, no `[gl] refused state`, scissored draws and clears executed,
  sliced transfers and provider waits counted; the software rendering is a diagnostic comparison.
  64 injected WAIT timeouts give one `permanent=0` loss and the next frame is back on the GPU;
  an endless timeout gives eight `permanent=0` losses then `permanent=1`.
- `tests/host/savage3d_fullsize.inc`: the two download-timeout checks now expect a resumable slice
  (`-EAGAIN`) that completes, not a failed context.
- `tests/host/win32/gl/census.c`: the census reference follows the trusted Savage (512 admitted,
  2048 refused, W ratio over 65536 refused, partial scissor admitted, empty scissor refused).

## Still open (hardware)

The next T23 Quake III run must show, per context:
`[gl] path=render3d phase=select reason=qualified ... depth=24 stencil=8`, then
`[gl] draws ... hw=<most> cpu=<few> refused=0 ... hardware=1 failed=0 losses=0 waits=<n>`,
no `[gl] refused state` lines for the eight states above (any new line names the next rule),
no `[gl] hardware lost`, and at release
`[3d] runtime state=release ... triangles=<nonzero> ... transfer_slices=<n> error=0`.
