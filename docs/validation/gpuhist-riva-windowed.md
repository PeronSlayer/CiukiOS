# Riva 128 windowed contexts (fx-gpuhist round 20, sub-task "Riva 128 windowed contexts")

Status: host-tested. Nothing of this ran in a guest or on a Riva 128; the exact-chip items are at the end.

## What the module does now

`ciukigl-riva128.dll` (`sdk/utah-historical/riva_module.c`) serves window drawables, not only the
full-screen lease:

- A window request is opengl32's `gl_mesa_lease` window branch: token = the drawable handle, generation = the
  framebuffer generation, width/height = the drawable, `format` 32 (round 20) or 16 (round 21: the context's format on a
  15/16-bit desktop, the only one this family runs), `levels` = 16. The module opens the kernel session with
  `CIUKI_RIVA_OPEN_WINDOWED` (`resource` = 1, the kernel's `RIVA128_DRM_OPEN_WINDOWED`); a 16-bit request is first a plain
  OPEN (a lease's), which the kernel refuses for a window drawable, and then the windowed one.
- The Utah driver gets a per-context server window record that is the drawable's own box: x = y = 0,
  width, height, one clip rectangle equal to it (`riva_gl.c make_window`). The picture lives at the origin of the
  client's back plane.
- Every CONTROL is verified by the kernel against the boxes the desktop published for the window (round 19). The
  client's draws go to its own back plane, which the verifier does not clip; only a draw into the screen plane has to
  lie inside one box.
- The swap is `cm_device_present_window` = `CIUKI_DRM_PRESENT_WINDOW`: the kernel composes, per box, a blit of the back
  plane (source = box - window origin) through the hardware clip into the screen, then hands the 2D objects back.
  The module's own swap (`cm_swap`) is flush + drain only (no `RivaSwapBuffers` blit: its blit would write the screen
  plane at drawable-relative coordinates).
- Round 22: single-buffered window contexts exist too, and `glDrawBuffer(GL_FRONT)` works: a window's FRONT plane is the screen, which
  the client may neither draw on nor read, so the module's layout of a windowed session names the back plane for the front plane as well
  (`riva_wire.c layout_of`; `riva_client.c` keeps one shadow for the two names), and opengl32 presents a front-buffer flush through the
  same PRESENT_WINDOW. (Rounds 20-21 refused single-buffered window contexts.) `cm_device_window_present` answers 1 for a rendering device.
- The kernel forgets the surfaces, the triangle object's state and the clip after each windowed request (its
  hand-back resets the verifier). `riva_glue.c` keeps the last of each and replays them at the head of every stream
  after the first of a windowed session (11 pairs, 13 with a clip the driver had set). The driver's own caches stay
  true because the hardware is brought back to them.

## Decisions taken (the lead may overrule)

1. **The window's picture is drawable-relative; the kernel offsets the copy.** Round 19's `nv3_3d_owner_present_window`
   copied source = destination (screen coordinates), which only a client that knows the window's screen position can
   use, and nothing tells the client: USER's `w32_user_gl_window` returns handle, generation, width, height; the
   PRESENT_WINDOW reply returns the stamp and size. The design record `docs/design/gl-window-regions.md` (model item 3)
   says the opposite of what round 19 implemented: "its buffers are drawable-relative; Mesa's `__DRIdrawable` keeps
   x = y = 0 and one full clip rectangle, the kernel owns the screen position", and Savage's `scanout_window` uses source
   = box - origin. The one kernel change of this task makes the Riva do the same
   (`nv3_3d_owner_present_window(..., origin_x, origin_y)`; the origin is `struct render3d_window` x, y). A moved window
   needs nothing from the client; no new wire field exists. The alternative (a field that tells the client its screen
   position and a re-render at every move) was not built.
2. **State replay in the glue, not the driver's reload flags.** The suggested `ciuki_utah_session_rebind` style reload
   (`rivaContext.bufRender = 0; rivaReload3D = rivaSyncPix = 1; NewState = ~0`) re-emits state at the driver's next
   primitive, and the glue may end a stream in the middle of a primitive list when the capture is nearly full; a stream
   that restarts at a vertex would have no surfaces and no state. The replay at the head of every stream is exact.
3. **A quad is never split.** `ciuki_riva_put` does not flush before the vertex whose FogAndIndex low 12 bits are `0x203`
   (the second triangle of a point or line quad, which reuses the slots 0 and 2 of the first). Harmless for lease
   sessions, needed for windows (the verifier forgets the slots at each request).
4. **Upstream bug fixed (build-copy patch 8):** `RivaPoints3D03`, `RivaAAPoints3D03`, `RivaPoints3D05`,
   `RivaAAPoints3D05` advance the clip rectangle pointer once per point inside the per-point loop; the windowed host
   test under AddressSanitizer found the over-read behind a one-rectangle clip list (the lease session read the garbage
   after its static window and so clipped every point after the first against it). The increment moves to the
   outer per-rectangle loop. `sdk/utah-historical/build.py patch_point_clip`; recorded in
   `third_party/utah-glx-historical/PATCHES.md`.

## Sources

- Windows ICD behaviour: Microsoft, "Loading an OpenGL Installable Client Driver"
  (<https://learn.microsoft.com/en-us/windows-hardware/drivers/display/loading-an-opengl-installable-client-driver>);
  Windows 98 ICDs render a window's back buffer in video memory and copy it to the window's visible region
  (`docs/design/gl-window-regions.md`, citing the Windows 98 Resource Kit `wrkc12_4.htm`).
- DRI1 drawable information: `XF86DRIGetDrawableInfo` returns the drawable's x, y, width, height, the front clip
  rectangles and the back buffer's own origin (`backX`, `backY`) and clip rectangles
  (<https://chromium.googlesource.com/chromium/deps/mesa/+/refs/heads/main/src/glx/XF86dri.c>); the stamp that tells a
  client the list changed (<https://sourceforge.net/p/dri/mailman/dri-devel/thread/20090828004952.GC2422@alien.local/>);
  X.Org server 1.7.7 `hw/xfree86/dri/dri.c` `DRIClipNotify` / `DRIGetDrawableInfo`, Mesa 7.11.2 `dri_util.c`,
  Linux v6.1 `savage_dispatch_swap` (all as already cited in `gl-window-regions.md`). The back buffer's separate
  origin in that call is the DRI1 precedent for decision 1.
- Utah-GLX cvs-20010702 (the pinned archive): `riva_ctx.c` `RivaClearBuffers03` and `RivaSwapBuffers`, `riva_prim.c` (the
  per-clip-rectangle loops and the four point functions of decision 4), `riva_glx.h` (`RIVA_CLIP3D`, `RIVA_STATE3D_03`).
- Kernel side: `src/kernel/drivers/video/riva128/nv3_3d_drm.c`, `nv3_3d_owner.c`, `nv3_3d_verify.c`,
  `src/kernel/core/display_drawable.c` (OPEN/CONTROL/PRESENT_WINDOW of a window drawable under the drawable lock).

## Tests

See `build/codex/gpuhist-riva-windowed-report.md` (commands, exit codes, mutation checks) and, for round 21, `tests/host/riva_wgl_test.c` scenarios `window`, `window-first`, `window32`, `window-other-family`, `window-no-mode`.

## Not covered (needs the lead, QEMU or hardware)

- Closed in round 21 (see `build/codex/gpuhist-riva-windowed-report.md`): opengl32 reaches the module from a process whose FIRST context is a
  window (a metadata QUERY names family 16; `riva_wgl_test.c window-first`), a 15/16-bit desktop takes the window branch for this family
  (`window`), and (round 21 only, superseded by round 22 below) a single-buffered window context was refused by the module and gave its GPU region back to USER.
- Closed in round 22 (docs/design/gpu-historical-ports.md "Round 22"): the exposure repaint no longer copies a partly drawn frame (the desktop's
  repaint carries `R3D_WINDOW_REPAINT`; the frontend refuses it with `-EAGAIN` while the back plane holds a frame the client has begun, and the
  client's own swap follows), and front-buffer drawing in a window context draws and shows the window's picture.
- What stays: a double-buffered window that draws the front buffer after a swap draws onto the plane its next frame clears; between the repaint
  being skipped and the client's next swap the exposed part shows what the screen held (no private front plane: a fourth screen-sized plane does
  not fit 4 MiB boards at 800x600 and above).
- Exact chip: the per-request 2D hand-back sharing the engine with the desktop's accelerator (round 19 ledger item), the
  blit's source/destination offset rule on silicon, hardware clip behaviour at box edges, `rivaSyncPix` behaviour after the
  hand-back.
