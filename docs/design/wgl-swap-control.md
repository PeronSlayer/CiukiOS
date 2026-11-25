# WGL swap control

The opengl32 personality exposes `wglGetExtensionsStringEXT` and
`wglGetExtensionsStringARB` through `wglGetProcAddress`. It adds
`WGL_EXT_swap_control` and its two procedure addresses only for a current,
non-capability, double-buffered drawable with a working provider boundary.

## Sources and decisions

- [Khronos WGL_EXT_swap_control, revision 1.5](https://registry.khronos.org/OpenGL/extensions/EXT/WGL_EXT_swap_control.txt):
  default interval 1, 0 disables synchronization, negative intervals fail with
  `ERROR_INVALID_DATA`, and no current drawable fails with `ERROR_DC_NOT_FOUND`.
  Numeric errors follow [Wine 10.0 winerror.h](https://github.com/wine-mirror/wine/blob/wine-10.0/include/winerror.h).
  The interval belongs to the window. Its implementation maximum is 4; larger
  values are silently clamped. No swap-control-tear extension is advertised.
- [Khronos WGL_EXT_extensions_string](https://registry.khronos.org/OpenGL/extensions/EXT/WGL_EXT_extensions_string.txt)
  defines the WGL discovery entry point.
- [Wine 10.0 winex11.drv/opengl.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/winex11.drv/opengl.c),
  `gl_drawable`, `X11DRV_wglSwapIntervalEXT`, `X11DRV_wglGetSwapIntervalEXT`:
  keep interval state on the drawable, update it only after a successful setter,
  and retrieve extension functions through WGL.
  [Wine 10.0 opengl32/wgl.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/opengl32/wgl.c)
  supplies the current-context and procedure-discovery front end.
- [Mesa 7.11.2 upstream release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/):
  the repository's unchanged upstream `src/mesa/drivers/dri/common/dri_util.c`
  (`driSwapControlExtension`) stores the drawable interval. `common/vblank.c`
  (`driWaitForVBlank`) queries the counter, waits for the previous sequence plus
  interval, and handles 32-bit sequence wrap. R128 `r128_ioctl.c` and Radeon
  `radeon_common.c` already call that routine in their swap paths. The CiukiOS
  adapters enable its interval flag only when `cm_display.wait_vblank` exists;
  they do not claim DMA IRQ support. `drmWaitVBlank` forwards primary-CRTC
  absolute/relative requests to that callback and rejects asynchronous signals,
  secondary CRTCs and read-only contexts. Wait errors reach `cm_swap`'s caller.

The WGL drawable table is bounded to 64 entries for the DLL lifetime. Window
handles are the key for USER windows, generational DC handles for memory
surfaces. Interval state survives context deletion/recreation and a context
moving to another drawable. An exhausted table withdraws extension support;
there is no allocation or panic path. Clean DLL unload resets the table.

The software provider waits before presentation on a rational refresh grid,
using `GetDeviceCaps(VREFRESH)` when it returns 20–200 Hz. When it reports a
firmware default (currently 0), the timer grid is 60 Hz, matching the existing
software presenter (`dd_slot_after` / `cvp_present_deadline`). This is timer
pacing, not a claim of physical retrace synchronization. Overruns do not add a
second wait. Only successful swaps update the previous slot. Interval 0 skips
the wait; front-buffer flush/finish paths do not acquire swap waits.

## Integration boundary

The directive describes a kernel `CIUKI_DRM_WAIT_VBLANK` operation from
fx-legacydrm. That operation and directive are absent from this worktree's
integration head: the public DRM operations currently stop at
`CIUKI_DRM_PRESENT_BOXES`. `cm_device` consequently cannot populate the new
private `cm_display.wait_vblank` callback yet. Radeon/Rage 128 tests exercise
that callback with a deterministic counter; production Mesa WGL does **not**
advertise swap control until the copied-device kernel callback is integrated.
No ABI number or record is guessed here. The existing display-acceleration
wait requires a display grant and is not substituted for a client's DRM lease.

Host evidence and required integration reruns are in
`build/codex/cxwglswap-report.md`. Hardware timing and QEMU were not run by
this implementer.

## Amendment 2026-11-25 (fx-legacydrm round 5): the kernel callback is integrated

The integration boundary above is closed by the merge with fx-legacydrm
(`docs/design/mesa-drm-port.md` L.9.1):

- One hook: `cm_display.wait_vblank(void *, struct ciuki_drm_wait_vblank *)`,
  populated by `cm_device` with `CIUKI_DRM_WAIT_VBLANK` (abi.h kind 12). The
  `(relative, sequence, *reply)` signature of this lane is replaced; libdrm
  `drmWaitVBlank` forwards the whole libdrm request and the kernel validates
  the type bits as Linux `drm_wait_vblank_ioctl` does, so "primary CRTC only,
  no signals" is now the kernel's answer (-EINVAL), not a local refusal.
- Swap control is offered only when the screen's IRQ_NR is non-zero (Mesa's
  `VBLANK_FLAG_NO_IRQ` rule) and the device's vblank has not timed out:
  production WGL advertises `WGL_EXT_swap_control` on Rage 128 and Radeon
  R100/R200 boards whose module interrupt is installed.
- A kernel wait that ends after its 3 s bound (-EBUSY) withdraws swap control
  for the device; the frame is still presented. Other wait errors propagate
  as before.
- Positive end-to-end tests through the kernel handler:
  `mesa_r128_wgl_test.c` and `mesa_radeon_wgl_test.c` (intervals 1/2/clamp/0,
  the timeout fallback).
