# fx-gpuhist round 25 D: the ViRGE (and Riva 128) as GL-module families of the WineD3D harness

Sources: Wine 9 (`third_party/wine9-d3d`: `dlls/wined3d/texture.c` glBindBuffer, `context_gl.c` context_choose_pixel_format,
`state.c` viewport offsets); Mesa 6.5.3 (`mga/mgavb.c`, `mach64/mach64_vb.c`, `i810/i810vb.c` GET_VERTEX_SIZE,
`tnl/t_vb_cliptmp.h`, `tnl_dd/t_dd_vbtmp.h` interp, `extensions.c`); S3 DB019-B 15.4.5.2, 19.4 (triangle registers, CLIP);
`src/kernel/core/render3d_transport.c` (the display lease's OPEN is `drm_dispatch_lease`); fx-i740 round 7 harness
(`module_family.py`, `module_loader.inc`).

## Findings (ViRGE, in the order they stopped D3D8/D3D9)
1. Harness fixture: the lease OPEN went through `drm_dispatch`, which `drm.c` takes for a window drawable's client
   (`window_open = !lease && !desktop`); the driver then refused it. The boundary now calls `drm_dispatch_lease`, as the kernel.
   (Not a 5:5:5/5:6:5 or pixel-format problem: opengl32 describes every 16 bpp format 5:6:5 and the QUERY passes.)
2. Module: no `GL_ARB_vertex_buffer_object` -> NULL `glBindBuffer` in WineD3D (PATCHES.md 45).
3. Module: unassigned `vertex_size` -> clipped vertices lost (PATCHES.md 46).
4. Kernel verifier (decision needed): WineD3D's screen-sized quad, clipped to the frustum, has edges at x = width and
   Y START = height; `s3v_verify.c s3v_geometry` refuses x > width-1 and y >= height. Patch: `s3v_verify_edge.patch`
   (right edge exclusive, Y START up to height; the state block binds CLIP to the surface and the chip model clips).
5. D3D7 Flip: `cm_device_present_plane(BACK)` is E_OPNOTSUPP and the kernel driver has no `present_plane`; D3D7 needs
   a PRESENT_PLANE request (BACK = the kernel swap, FRONT = nothing).

Riva 128: its closure is 32-bit (Utah-GLX, `-m32`); the module builds (`build_host_module`, i386 object, cm_* only) but
the harness is x86-64: it needs an i386 mode in `tests/host/win32/d3d9/build.py` (Wine, Mesa, TinyGL, vkd3d units with `-m32`).
