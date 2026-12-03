# fx-gpuhist round 28: ViRGE D3D7 (refused streams fail alone, crossed setups dropped), Riva 128 pixel buffer objects, sanitized WineD3D tier

Date: 2026-11-29. Host evidence only (no QEMU, no image). The full verification table, the mutants and the logs are in
`build/codex/gpuhist-report.md` (section "Round 28").

## WineD3D harness (tests/host/win32/d3d9, i386 mode for Riva)

Overlay `build/codex/r26/R-overlay` (fx-i740's harness with round 26's `module_family_s3v.patch` and
`module_family_riva_i386.patch`, round 27's `module_family_present_plane.patch`), plus
`build/codex/r28/sanitized_i386_link.patch` (`build.py`: `-Wl,--no-export-dynamic` on the i386 ASan link,
`-fno-sanitize=alignment` for the Wine objects of the i386 tier). Command: `flock build/codex/gpuhist-r28.lock nice -n 19
timeout 900 python3 -B -m tests.host.win32.d3d9.build --driver <family> [--sanitize]` from the overlay.

| Family | Tier | D3D7 | D3D8 | D3D9 |
| --- | --- | --- | --- | --- |
| ViRGE | plain | PASS: streams 44, triangles 78, fills 45, refusals 0, violations 0 | PASS: triangles 28, refusals 0 | PASS: triangles 40, refusals 0 |
| ViRGE | ASan+UBSan | PASS (same counts) | PASS | PASS |
| Riva 128 | plain (i386) | PASS: streams 29, pairs 3242, triangles 130, refusals 0, violations 0 | PASS: triangles 46 | PASS: triangles 66 |
| Riva 128 | ASan+UBSan (i386) | PASS | PASS | PASS |

ViRGE D3D7, which stopped in round 27 at the parked-device frame, passes: the near-degenerate second triangle is dropped by the
client (option A) and draws nothing, so no stream is refused; option C (a refused stream fails only its request) is in place
and host-tested but was not needed by the scene. Riva 128 now runs WineD3D's PBO probe (`test_pbo_functionality`) with
GL_ARB_pixel_buffer_object advertised.

## Defects found by the sanitized tier (fixed)

| Where | Check | Fix |
| --- | --- | --- |
| Mesa 6.5.3 `math/m_matrix.c` analyse_from_scratch, `main/imports.h` DIFFERENT_SIGNS (shared core) | UBSan shift | unsigned constants; Mesa 21.3.9 `signbit` form (PATCHES.md 50) |
| Mesa 6.5.3 `s3v_tritmp.h` SET_UVWD | UBSan shift of -1 | multiplication by the same power of two (PATCHES.md 51) |
| Mesa 6.5.3 `s3v_texmem.c:153` s3vUploadTexLevel | ASan heap-buffer-overflow | `s3vChooseTextureFormat`: the formats the upload reads (PATCHES.md 52) |
| Mesa 3.2 `matrix.c:721` | UBSan shift | unsigned constants (Utah PATCHES.md round 28) |
| Utah `riva_tex.c` RivaLoadTexels (1x1 level) | ASan heap-buffer-overflow | second texel of a pair kept inside the level (Utah PATCHES.md round 28) |
| Harness i386 link (no i386 `.syms` list on this host: `--export-dynamic`) | link | `-Wl,--no-export-dynamic` (overlay patch) |
| Wine `LIST_FOR_EACH_ENTRY` on i386 (MSVC 8-byte alignment of 64-bit types) | UBSan alignment | `-fno-sanitize=alignment` for Wine objects of the i386 tier only (overlay patch) |

## Host suites added or changed

- `tests/host/s3v_module_test.c`: `crossed` (decision a: round 27's refused words through the real verifier and the client
  check, L/R flipped accepted by both; a GL sliver dropped with no refusal or GL error; refused streams inside a frame and a
  swap fail alone, the next stream draws with its state block restated), `texformats` (WineD3D's sized formats RGBA8, RGB5,
  RGB5_A1, RGB8 reach the heap as the original converter packs them).
- `tests/host/gpuhist_s3v_line_test.c`, `tests/host/gpuhist_dma_test.c`: a whole state block with no primitive is admitted;
  truncated state blocks, autoexecute-off state blocks and partial triangles stay refused.
- `tests/host/riva_module_test.c` `bufobj`: 7b WineD3D's PBO probe call for call (exact round trip, pack buffer, the format/type
  errors), 7c WineD3D's 1x1 dummy texture bound and drawn, and a general glLoadMatrixf matrix, under ASan/UBSan.
- `tests/host/test_s3virge_ddx.py` (round 27 addendum 2): the ViRGE driver's one `.render3d` is the historical client's DRM
  frontend (`s3virge_3d_backend` in `s3v_3d_drm.c` over `historical/`), instead of "no .render3d".

## Sources

- S3 DB019-B ViRGE Integrated 3D Accelerator (August 1996; SHA-256 `d9caf3430ced5db7b7985b5ef3bc4a283c457c75f78026887e06e47d151cd602`):
  15.4.3 Autoexecute (p. 15-6), 15.4.5.2 3D Triangle Drawing (p. 15-23), 19.4 CMD_SET bit 0.
- Mesa 6.5.3 `drivers/dri/s3v/s3v_tritmp.h` (SET_XY, SET_DIR, SET_UVWD, `if (dy02 == 0)`), `s3v_texmem.c` s3vUploadTexLevel,
  `s3v_tex.c` s3vInitTextureFuncs, `r128/r128_tex.c` r128ChooseTextureFormat, `mga/mgatex.c` mgaChooseTextureFormat,
  `math/m_matrix.c`, `main/imports.h`; Mesa 7.11.2 and 21.3.9 `math/m_matrix.c` (unchanged expressions), Mesa 21.3.9
  `main/macros.h` DIFFERENT_SIGNS; Mesa 6.2.1 `teximage.c` _mesa_GetTexImage, Mesa 7.11.2 `texgetimage.c`
  getteximage_error_check and `extensions.c` (`_mesa_enable_sw_extensions`).
- Utah-GLX cvs-20010702 (Mesa 3.2.1 core): `teximage.c` gl_GetTexImage, `image.c` gl_sizeof_packed_type /
  gl_is_legal_format_and_type, `readpix.c`, `matrix.c`, `servGL/hwglx/nv/riva_tex.c` RivaLoadTexels; utah-glx levent
  2003-02-20 `glx-xf4/servGL/hwglx/nv/riva_tex.c` (same loops).
- Wine 9 `dlls/wined3d/adapter_gl.c` test_pbo_functionality, `device.c` wined3d_device_gl_create_dummy_textures,
  `include/winnt.h` 519-520, `include/wine/list.h` LIST_FOR_EACH_ENTRY.
- clang driver (CommonArgs.cpp addSanitizerRuntimes: `--dynamic-list` when the runtime's `.syms` exists, `--export-dynamic`
  otherwise); this host's `/usr/lib/clang/23/lib/` ships `libclang_rt.asan-x86_64.a.syms` and no i386 list.
