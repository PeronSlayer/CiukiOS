# fx-gpuhist round 27: ViRGE scissored clears and draw buffer, Riva 128 buffer objects, Rage 128 frame counter, Savage depth 15

Date: 2026-11-29. Host evidence only (no QEMU, no image). The full verification table, the mutants and the logs are in
`build/codex/gpuhist-report.md` (section "Round 27").

## WineD3D harness (tests/host/win32/d3d9, i386 mode for Riva)

Overlay `build/codex/r26/R-overlay` (fx-i740's harness with round 26's `module_family_s3v.patch` and
`module_family_riva_i386.patch`), plus `build/codex/r27/module_family_present_plane.patch` (module_loader.inc,
mesa_common.inc: a family whose module presents a Flip itself, the Riva 128, has its PRESENT_PLANE counted at the module's
entry). Command: `flock build/codex/gpuhist-r27.lock nice -n 19 timeout 900 python3 -B -m tests.host.win32.d3d9.build
--driver <family>` from the overlay.

| Family | D3D7 | D3D8 | D3D9 |
| --- | --- | --- | --- |
| Riva 128 | PASS: streams 29, pairs 3242, triangles 130, refusals 0, violations 0 | PASS: triangles 46, refusals 0 | PASS: triangles 66, refusals 0 |
| ViRGE | FAIL at the parked-device frame (below) | PASS: triangles 28, refusals 0 | PASS: triangles 40, refusals 0 |

Riva 128, what made it pass: GL_ARB_vertex_buffer_object in client memory (`sdk/utah-historical/riva_bufobj.c`), one
texture unit (the probe prints `units=1`), and `cm_device_present_plane(BACK)` as the original swap. Wine's PBO probe is not
run: only the vertex buffer extension is advertised (Mesa 3.2's `gl_GetTexImage` rejects `GL_UNSIGNED_INT_8_8_8_8_REV`).

ViRGE D3D7 now passes, in order: the scissored partial clears (round 26's stop), the selected-plane Flips back and front with
no attachment transfer, the failed-present/Restore sub-test, SetCooperativeLevel again, the normal level with the device
(chain lost, swapchain parked), back to full screen, the device released at the normal level, the parked 2D on the CPU path
and the parked device's draw. The stream holding the parked frame is flushed at teardown and the kernel verifier refuses it
at `s3v_verify.c:70` (the per-row major/minor order): its second triangle, as the original `s3v_tritmp.h` SET_DIR computes
it (direction from vertex 1 against the 0-2 edge, rows truncated to integers), has edges with the same slope (0xffea9c41)
whose major start (0x13f52360) lies 0.49 pixel left of the minor start (0x13fd08a0) while the direction bit says major
right of minor, for all 239 rows. The client's transport error is then sticky and every later GL call fails. Decision
needed (report).

## Host suites added or changed

- `tests/host/s3v_module_test.c`: `render` (a scissored colour+depth clear is two fills painting exactly the box, no CPU
  span; an empty box writes nothing), `front` (the screen plane's scissored fill), `contexts` (round 26 addendum: double,
  single, double, double after GL_FRONT; the engine follows glDrawBuffer; front and back work in one batch are separate
  streams, none refused).
- `tests/host/riva_module_test.c` `bufobj`: vertex, element, moved-store, mapped and shared-context draws equal the
  glBegin picture byte for byte on the chip model; pixel unpack/pack buffers; 5 out-of-store draws dropped; the
  extension's errors; one texture unit; every object freed with the last context. `render`: PRESENT_PLANE BACK is the
  original swap, FRONT copies nothing.
- `tests/host/r128_window_present_test.c`: the converting PRESENT writes LAST_FRAME_REG once, after the converted frame,
  with the value of the BLIT path.
- `tests/host/savage_ddx_test.c` (CR67 per depth, depth 15 included) and `savage_platform_test.c` (mode 0x131 runs at depth
  15 and publishes X1R5G5B5).

## Sources

- Mesa 6.5.3 (vendored `third_party/mesa-6.5.3-historical`): `drivers/dri/s3v/s3v_state.c` s3vDDClear, s3vDDSetDrawBuffer,
  s3vUpdateClipping; `s3v_tritmp.h` SET_DIR; `main/bufferobj.c`, `main/varray.c`, `main/api_validate.c`, `main/buffers.c`
  `_mesa_drawbuffers`, `main/extensions.c` `_mesa_enable_sw_extensions`; `drivers/dri/mga/mga_xmesa.c`, `s3v/s3v_context.c`
  (MaxTextureUnits).
- Mesa 3.2.1 (Utah-GLX cvs-20010702): `varray.c`, `extensions.c gl_extensions_add`, `teximage.c gl_GetTexImage`,
  `image.c gl_pixel_addr_in_image`, `unpack_bitmap`, `attrib.c` client attribute stack.
- Wine 9 (`third_party/wine9-d3d`): `dlls/wined3d/texture.c` (unconditional unbind of GL_PIXEL_UNPACK_BUFFER),
  `adapter_gl.c` (MAP_GL_FUNCTION, `test_pbo_functionality`), `context_gl.c` (`apply draw buffers`).
- Linux v6.1 `drivers/gpu/drm/r128/r128_state.c` r128_cce_dispatch_swap (vendored `third_party/linux-dri1-drm/r128`).
- xf86-video-sis 0.12.0 `sis_driver.c` 4015-4037; xf86-video-tdfx 1.5.0 `tdfx_driver.c` 891-904; xf86-video-savage 2.3.9
  `savage_driver.c` 1121-1144 and 3738-3770, `savage_xaa.c` 166-176 (vendored under `third_party/`).
