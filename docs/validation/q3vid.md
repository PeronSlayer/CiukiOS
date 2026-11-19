# q3vid: Quake III mouse route and resolution change

Status: host-tested on 2026-11-19. The T23 records to check are at the end.

Trial log of test build a92b2aa0 (integration ca6d8ef06), read in place
(`legacy/local/physical/a92b2aa0/q3-1245.txt`). The owner reported lag spikes
during play and a crash after lowering the resolution in Quake III.

## What the log shows

**Lag.**
- The display cost of the game is now small: `[3d] cpu pid=22 ... display_us` is 5 to 96 ms/s, and the `[3d] sleep ... fence_sleeps=` records are present.
- `desktop_us` stays at 78 to 196 ms/s.
- Every `[desktop] lease` record of the play sessions says `route=refused:-16`. It says `route=no-pointer-window` only before the game captured the mouse.
- No `[input] lease route=armed` record exists. The desktop forwarded every mouse event to the game as two channel messages (the cost that fx-dinputdirect was written to remove).

**Crash.**
1. Quake III's `vid_restart` to `r_mode 2` (512x384x16) ran the renderer shutdown.
2. The new lease was granted (`present_lease=grant ... mode=339`, serial 3).
3. `wglMakeCurrent` opened the Mesa device. `[gl] mesa phase=open ... waited_ms=1030`: the open waited about 1 s for the 2D/3D activation of the new mode.
4. In that second the desktop took the focus (`[desktop] focus pid=0 ... app=desktop`) and revoked the lease (serial 3).
5. The game window was activated twice and the lease was granted again twice (serials 4 and 5).
6. About a second after the third grant the process ended with `[win32] exit pid=22 code=00000001 reason=normal`. There was no renderer shutdown (no `wgl phase=unbind`, no `cds-restore`).

## Root causes

1. **The route was refused with EBUSY for every native-driver lease.**
   - `src/kernel/proc/lease_input.c` refused the route when `display_fullscreen_active()` was true.
   - That predicate (`core/display.c`) is `fullscreen_display || present_provider`.
   - `present_provider` is set for the whole life of any present lease whose mode a native driver set. On the Savage that is every game lease.
   - The check was meant for the DOS full screen only (fx-dinputdirect: "no DOS full screen runs"). The host test never defined the predicate (a weak symbol), so it never saw the conflict.
   - The desktop also never asked again after a refusal (`LEASE_ROUTE_REFUSED` was kept for the whole lease).

2. **The pointer was not confined to the leased screen.**
   - During a lease the desktop keeps its own 1024x768 coordinate space.
   - The pointer could stand anywhere in it, also outside the leased mode. After the change to 512x384 the pointer was still at the desktop's centre (512,384), just outside the game's screen.
   - A click there landed on the desktop. `desk_focus(-1)` left the lease holder's application, and the lease was revoked while the renderer was still opening.
   - Windows 98 sets the screen to the mode that ChangeDisplaySettings chose, and the cursor cannot leave the screen. Wine clips the cursor to a foreground full-screen window (`clip_fullscreen_window`).

3. **The GL device stayed bound to the revoked lease, and the Savage driver called exit(1).**
   - `sdk/mesa/device.c` opened the DRM device on the lease's token and generation and never followed another one (`cm_device_matches`).
   - After the regrant every control went to the kernel with the dead token. `w32_render3d_call` answered EACCES (`display_present_drm_live`), and the platform glue returned the error to the upstream driver.
   - Mesa 7.11.2 treats every DRM ioctl failure as fatal:
     - `savageioctl.c` `savageFlushCmdBufLocked` calls `exit(1)` after "cmdbuf ioctl returned";
     - `savageEmitEventLocked` and `savageWaitEvent` do the same.
   - That exit is the game's exit code 1.
   - On Linux this cannot happen. A DRI1 client takes the hardware lock before each submission (`LOCK_HARDWARE`, libdrm `drmGetLock`). While the X server is switched away it holds that lock, so the client sleeps and never sends an ioctl without a lease. The kernel DRM rejects such an ioctl (`LOCK_TEST_WITH_RETURN`, Linux 6.1.100 `savage_bci.c`).

## Sources

- Quake III Arena GPL source (id Software), `code/win32/win_glimp.c`: `GLimp_Shutdown`, `GLW_CreateWindow`, `GLW_InitDriver` (TRY_PFD_FAIL_HARD when `wglMakeCurrent` fails), `GLW_StartOpenGL`. Also `win_wndproc.c` (WM_ACTIVATE, `VID_AppActivate`) and `win_main.c` (`Sys_Error`, `Sys_Quit`). https://github.com/id-Software/Quake-III-Arena/tree/master/code/win32
- Mesa 7.11.2, `src/mesa/drivers/dri/savage/savageioctl.c`: `exit(1)` on a failed `DRM_SAVAGE_BCI_CMDBUF`, `EVENT_EMIT` or `EVENT_WAIT`. Also `savage_xmesa.c` `savageGetLock` and `common/texmem.c` (in `third_party/mesa-7.11.2`).
- Linux 6.1.100 `drivers/gpu/drm/savage/savage_bci.c` and `savage_state.c`, `LOCK_TEST_WITH_RETURN` (in `third_party/linux-savage-drm`).
- Wine 9.0 `dlls/win32u/input.c` `clip_fullscreen_window`: the cursor is clipped to the monitor of a foreground full-screen window. https://gitlab.winehq.org/wine/wine/-/blob/wine-9.0/dlls/win32u/input.c
- Microsoft, ChangeDisplaySettings and ClipCursor (the cursor moves on the screen, whose size is the display mode). https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa and https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-clipcursor

## Decisions

### Kernel route

`display_dos_fullscreen_active()` is new in `core/display.c` and returns `fullscreen_display` only. `lease_input_route` refuses with EBUSY only under the trusted console or a DOS full screen.

The other callers of `display_fullscreen_active()` keep the combined meaning on purpose:
- `grants.c` `user_draining` (concealment);
- the audio worker pace;
- the resource status `fullscreen` flag;
- the lease grant's own refusal;
- the pointer self-test skip.

### Leased screen

`desk_lease_screen` is new in `apps/desktop/input.c`. While a lease is active it returns the box at the desktop's origin that the leased mode covers: the mode times the lease window's scale.

The pointer is confined to that box at these points:
- at the grant (`lease_request`);
- at the reactivation (`desk_v3_reactivate`);
- on every motion;
- on `SetCursorPos` (`DESK_V3_WARP`).

The kernel route uses the box as its screen. The revoke frees the pointer again.

### Route arming

- A refused arm is asked again once a second, no longer once per lease.
- A new lease generation (a mode change or a reactivation) arms the route again even when its parameters did not change, because the kernel's revoke disarmed it.
- The kernel's position is adopted whenever it lies on the desktop. Before, it was adopted only when the route's screen was the whole desktop.

### Mesa device follows the lease (platform glue)

Lease loss is now handled as lock contention, not as a device failure.

**Discard while lost.** A lease-bound operation that the kernel answers with EACCES marks the device lost. From then on the device does no hardware work and reports success, as a DRI1 client whose work never reached the chip.

**Follow.** `cm_device_follow` is new:
- The program's next lease of the same drawable layout reopens the device with DRM_OPEN on the new tuple.
- The layout must be identical; only the generation may differ.
- Every 64 KiB texture granule ever uploaded is written again, from the RAM images the driver already keeps (the card heap in `display.framebuffer`, the AGP heap in `display.agp`). The kernel frees a lease's card and AGP memory at the revoke.
- The family's new `rebound` hook then drops the old device's fence numbers.

**Savage `rebound`.**
- `lastSwap = 0`. Without it, `savageSwapBuffers` would wait for an event number of the old device, which is EINVAL and therefore exit(1).
- `ctxOwner = 0` and the lock word 0. The next `LOCK_HARDWARE` is then contended and `savageGetLock` re-emits the complete register state.

**i810 `rebound`.** It clears the sticky error. Its textures go through `display.upload`, and its SAREA ages are copied from each kernel answer.

**Families without `rebound` keep the old behaviour.** Their device memory cannot be rebuilt by the glue:
- MGA uploads textures by DMA (`DRM_MGA_ILOAD`);
- Rage 128 uploads them with the kernel blit (`DRM_R128_TEXTURE`);
- SiS and Unichrome allocate texture memory in the kernel DRM (`SIS_FB_ALLOC`, `DRM_VIA_ALLOCMEM`).

Carrying those across a lease needs kernel-side state and is recorded as the next step for those families.

**A different layout is refused.** The program must create a new context, as Quake III does in `vid_restart`. It is recorded once per lease.

**WGL (`sdk/win32/opengl32/mesa.c`).**
- `wglMakeCurrent` of a hardware context whose lease is momentarily gone succeeds; its work is discarded. Before, it failed, and `GLW_InitDriver` treats that as fatal.
- `SwapBuffers` follows the lease. While the new lease is still activating (DRM_OPEN answers EBUSY), the frame is dropped and the next present asks again.
- New records, one per transition:
  - `[gl] mesa phase=lost`;
  - `[gl] mesa phase=rebound ... rebinds= replayed_bytes=`;
  - `[gl] mesa phase=rebind result=refused`.

## Tests (host)

| Test | What it shows | Old code |
| --- | --- | --- |
| `tests/host/lease_input_test.c` `test_native_provider_lease` (`test_lease_input.py`) | A native-driver lease (`display_fullscreen_active` true, no DOS full screen) arms the route and delivers motion. A DOS full screen still gets EBUSY. | fails: EBUSY, no records |
| `tests/host/desktop/v3_test.c` `q3vid_lease_screen_test` (`test_v3`) | Pointer confined at the grant, on motion and on WARP. Route on the 320x200 leased screen. EBUSY retried after 1 s, not before. A new generation arms again. Revoke frees the pointer. | fails: pointer at 700,500, route width 800, no retry |
| `tests/host/mesa_q3vid.inc` in `mesa_wgl_test.c` (`test_mesa_wgl.py`) | Real WGL, Mesa Savage and the copied DRM verifier. Revoke under a running game, then regrant: no exit, no GL error, the device reopened, the textures written back byte for byte. Five `vid_restart` rounds with the lease revoked right after DRM_OPEN and granted again, each presenting 3 frames. A different layout refused once, and the next context opens. | the process exits with status 1 at the first flush after the revoke (Mesa `exit(1)`) |
| `tests/host/mesa_i810_wgl_test.c` (expectation changed) | A context whose window's lease token changes stays current instead of failing `wglMakeCurrent`. While the new lease cannot be opened (EBUSY) it keeps its own lease. | asserted failure |
| `tests/host/desktop/v3-goldens.json` | 10 frames whose pointer was at the desktop centre during a 320x200 lease now show it at (319,199). Only the pointer sprite differs (414 pixels, box 319..414 x 199..320), checked against frames built from the integration head. | |

## T23 records to check

Play Quake III, then change the resolution in the menu (Setup, System, Video Mode) a few times, including 512x384. Use Alt+Tab once during play.

- `[input] lease route=armed holder=<q3 pid> relative=1 clip=... speed=...` within a second of play. `[desktop] lease ... route=armed` and `inputs=` near 0 while playing.
- `[3d] cpu pid=<q3> ... desktop_us=` a few ms/s during play. The trial had 78 to 196 ms/s.
- After each mode change: `[display] present_lease=grant ... mode=<new>`, then `[gl] mesa phase=open result=opened`, then `[gl] second ... frames=` records. No `[win32] exit pid=<q3> code=00000001`.
- If a revoke happens under the game (Alt+Tab):
  - `[gl] mesa phase=lost token=... generation=...`;
  - on the return, `[gl] mesa phase=rebound token=<new> ... rebinds=N replayed_bytes=...`;
  - then `[gl] second` records again.
- `[gl] mesa phase=rebind result=refused` must not appear when the same mode returns.
- No `[desktop] focus pid=0 ... app=desktop` between a game's `present_lease=grant` and its first `[gl] second`, unless Alt+Tab was pressed.
